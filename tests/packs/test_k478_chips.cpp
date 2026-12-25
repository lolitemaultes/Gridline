// K-478 L3: the filter chips' search text (core/BrowserQueryEdit.h). A chip writes the search syntax and
// reads it back; the search field stays the one source of truth. Silent.
#include <string>
#include <vector>
#include "../Check.h"
#include "core/BrowserIndex.h"
#include "core/BrowserQueryEdit.h"
#include "k478_query_fixture.h"

using namespace gl;

namespace {

void testTokens() {
  const auto t = browserq::tokens("  kick  like:\"Big Kick 2.wav\"   bpm:120-128 ");
  expect(t.size() == 3 && t[0] == "kick" && t[1] == "like:\"Big Kick 2.wav\"" && t[2] == "bpm:120-128", "tokens: spaces split, quotes keep theirs");
  expect(browserq::keyOf("Tempo:120") == "bpm" && browserq::keyOf("length:2") == "len" && browserq::keyOf("dur:1") == "len" &&
             browserq::keyOf("sounds:kick") == "sound" && browserq::keyOf("fit:song") == "fits" && browserq::keyOf("lufs:-9") == "loud",
         "keyOf: every spelling maps to one key");
  expect(browserq::keyOf("kick").empty() && browserq::keyOf("#kick").empty() && browserq::keyOf("\"a:b\"").empty(), "keyOf: words, #tags and quoted text have none");
}

void testValueAndSet() {
  expect(browserq::value("kick key:am bpm:120-128", "key") == "am", "value: key");
  expect(browserq::value("kick TEMPO:120-128", "bpm") == "120-128", "value: any spelling");
  expect(browserq::value("kick", "key").empty(), "value: none");
  expect(browserq::set("kick", "key", "am") == "kick key:am", "set: added at the end");
  expect(browserq::set("key:am kick", "key", "c") == "key:c kick", "set: in its place");
  expect(browserq::set("tempo:90 kick bpm:100", "bpm", "120-128") == "bpm:120-128 kick", "set: one token of the key stays");
  expect(browserq::set("kick key:am loop", "key", "") == "kick loop", "set: empty removes");
  expect(browserq::set("", "fits", "song") == "fits:song", "set: on an empty field");
  expect(browserq::set("key:am", "key", "").empty(), "set: removing the last token leaves nothing");
  expect(browserq::set("like:\"Big Kick.wav\"  key:am", "key", "f") == "like:\"Big Kick.wav\" key:f", "set: other tokens keep their text");
}

void testLists() {
  expect(browserq::listHas("kick,snare", "snare") && !browserq::listHas("kick,snare", "hat") && !browserq::listHas("", "kick"), "listHas");
  expect(browserq::listToggle("", "kick") == "kick" && browserq::listToggle("kick", "snare") == "kick,snare" &&
             browserq::listToggle("kick,snare", "kick") == "snare" && browserq::listToggle("snare", "snare").empty(),
         "listToggle: add and take away");
}

// What a chip writes, the index reads as the chip meant it.
void testParsed() {
  std::string q = browserq::set("", "key", "am");
  q = browserq::set(q, "bpm", "120-128");
  q = browserq::set(q, "shot", browserq::listToggle(browserq::listToggle("", "oneshot"), "loop"));
  q = browserq::set(q, "tone", "dark..warm");
  q = browserq::set(q, "fits", "song");
  q = browserq::set(q, "sound", "kick,snare");
  const browse::Query p = browse::parseQuery(q);
  expect(p.key == 9 && p.minor == 1, "parsed: key");
  expect(p.bpmLo <= 120 && p.bpmHi >= 128 && p.bpmLo > 100, "parsed: tempo");
  expect(p.shots.size() == 2, "parsed: lengths");
  expect(p.toneLo == 0.0f && p.toneHi > 0.0f && p.toneHi < 1.0f, "parsed: tone");
  expect(p.fitsMin > 0.0f, "parsed: fits");
  expect(p.sounds.size() == 2, "parsed: types");
  expect(p.words.empty(), "parsed: nothing left over as a word");
}

// The Type chip's list: the finer type where the facts give one, else the heard sound; most first.
void testTypeCounts() {
  browse::Index ix;
  auto fx = k478q::fixture();
  fx[0].type = "kick-808";  // one kick has a finer type
  for (const auto& m : fx) ix.put(m);
  const auto c = ix.typeCounts();
  auto count = [&c](const std::string& t) {
    for (const auto& [n, k] : c)
      if (n == t) return k;
    return 0;
  };
  int kicks = 0, drums = 0;
  for (const auto& m : fx) kicks += m.type.empty() && m.sound == "kick", drums += m.type.empty() && m.sound == "drums";
  expect(count("kick-808") == 1 && count("kick") == kicks && count("drums") == drums && drums > 0, "typeCounts: types, else sounds");
  bool sorted = !c.empty();
  for (size_t i = 1; i < c.size(); ++i) sorted = sorted && c[i - 1].second >= c[i].second;
  expect(sorted, "typeCounts: most first");
}

}  // namespace

int main() {
  testTypeCounts();
  testTokens();
  testValueAndSet();
  testLists();
  testParsed();
  return finish();
}
