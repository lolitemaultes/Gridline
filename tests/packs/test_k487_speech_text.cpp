// Gridline - K-487 phase 2: Speech engine 2's front end (core/SpeechFront.h): what a text is said as.
//   - Two word lists: k487_words.tsv, which the rules and the word list were made with, and k487_heldout.tsv, which nothing is tuned
//     on (only its totals are looked at; the same author wrote it and the rules). Over half of its words are on the word list too,
//     so its results without the list are held as numbers of their own. The errors allowed may only shrink.
//   - Numbers, short forms, signs, accents, marks, sounds written out, the user's own words.
//   - Stress, timing and melody: what a listener needs to tell a question from a statement.
//   - Any bytes at all.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "K487Words.h"
#include "core/SpeechEnglishWords.h"
#include "core/SpeechFront.h"

using namespace gl;
namespace front = gl::speech::front;

namespace {

std::vector<std::string> names(const std::vector<front::Sound>& s) {
  std::vector<std::string> o;
  for (const auto& x : s) o.push_back(x.name);
  return o;
}
std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
std::string joined(const std::vector<std::string>& v) {
  std::string o;
  for (const auto& x : v) o += (o.empty() ? "" : " ") + x;
  return o;
}
std::string said(const std::string& text, const front::Options& o = {}) {
  std::string out;
  for (const auto& w : front::analyse(text, o).words) out += (out.empty() ? "" : " ") + joined(w.words);
  return out;
}
// "HH AH L OW1": with the stress of the vowels
std::string sounds(const std::vector<front::Sound>& s) {
  std::string o;
  for (const auto& x : s) o += (o.empty() ? "" : " ") + x.name + (x.stress ? std::to_string(x.stress) : "");
  return o;
}

void testWords() {
  const auto list = [](const std::string& w) { return names(front::sayWord(lower(w))); };
  const auto rules = [](const std::string& w) { return names(front::sayWord(lower(w), {}, false)); };
  const char* const tuned = "tests/fixtures/k487_words.tsv";
  const char* const other = "tests/fixtures/k487_heldout.tsv";
  const k487::Score a = k487::score(tuned, list), b = k487::score(other, list), c = k487::score(tuned, rules), d = k487::score(other, rules);
  std::printf("# the list it was made with: %zu of %zu words right, sounds wrong %.1f %%; the word itself not looked up: %zu, %.1f %%\n", a.right, a.words, a.wrong, c.right, c.wrong);
  std::printf("# the held-out list: %zu of %zu words right, sounds wrong %.1f %%; the word itself not looked up: %zu, %.1f %%\n", b.right, b.words, b.wrong, d.right, d.wrong);
  expect(a.words == 313 && b.words == 230, "words: both lists are read");
  expect(a.right >= 313, "words: the whole first list is right");
  // Added words must not hide worse rules. With the word itself not looked up, its parts still are ("songs" finds "song"), so words
  // added to the list can raise that number as well. The spelling rules alone never look at the list: only they can change the last one.
  const auto spelled = [](const std::string& w) {
    std::vector<front::Sound> s;
    front::english().rules(lower(w), s);
    return names(s);
  };
  const k487::Score e = k487::score(other, spelled), f = k487::score(tuned, spelled);
  std::printf("# the spelling rules alone: held-out %zu of %zu, sounds wrong %.1f %%; first list %zu, %.1f %%\n", e.right, e.words, e.wrong, f.right, f.wrong);
  // Errors allowed: they may only shrink.
  constexpr size_t kHeldOut = 9, kHeldOutNotLookedUp = 57, kHeldOutRulesOnly = 56, kFirstNotLookedUp = 83;
  expect(b.words - b.right <= kHeldOut && b.wrong <= 1.05, "words: the held-out list is no worse than before");
  expect(d.words - d.right <= kHeldOutNotLookedUp && d.wrong <= 6.85, "words: the held-out list, the word itself not looked up, is no worse than before");
  expect(e.words - e.right <= kHeldOutRulesOnly && e.wrong <= 6.85, "words: the held-out list by the spelling rules alone is no worse than before");
  expect(c.words - c.right <= kFirstNotLookedUp && c.wrong <= 9.95, "words: the first list, the word itself not looked up, is no worse than before");

  size_t bad = 0;
  const std::vector<std::string> all = front::englishWords();
  for (const std::string& w : all) {
    std::vector<front::Sound> s;
    const bool ok = front::english().known(w, s);
    size_t vowels = 0, stressed = 0;
    for (const auto& x : s) vowels += front::isVowel(x.name), stressed += x.stress == 1;
    if (!ok || (vowels && stressed != 1)) ++bad, std::printf("  %s\n", w.c_str());
  }
  expect(all.size() > 1300 && bad == 0, "words: every word on the list is sounds, with one main stress");
}

void testEndings() {
  struct Case {
    const char* word;
    const char* want;
  };
  const Case cases[] = {{"cats", "K AE1 T S"}, {"dogs", "D AO1 G Z"}, {"horses", "HH AO1 R S AH Z"}, {"walked", "W AO1 K T"}, {"played", "P L EY1 D"}, {"wanted", "W AA1 N T AH D"},
                        {"making", "M EY1 K IH NG"}, {"running", "R AH1 N IH NG"}, {"opening", "OW1 P AH N IH NG"}, {"happiness", "HH AE1 P IY N AH S"}, {"slowly", "S L OW1 L IY"},
                        {"songbook", "S AO1 NG B UH2 K"}, {"unhappy", "AH2 N HH AE1 P IY"}, {"john's", "JH AA1 N Z"}, {"don't", "D OW1 N T"}, {"nation", "N EY1 SH AH N"},
                        {"celebration", "S EH2 L AH B R EY1 SH AH N"}, {"fantastic", "F AE N T AE1 S T IH K"}};
  for (const Case& c : cases) {
    const std::string got = sounds(front::sayWord(c.word));
    if (got != c.want) std::printf("  %s: %s, not %s\n", c.word, got.c_str(), c.want);
    expect(got == c.want, (std::string("endings: ") + c.word).c_str());
  }
  std::string cut;
  for (const auto& s : front::sayWord("extra")) cut += (s.syllable ? "." : "") + s.name;
  std::string cut2;
  for (const auto& s : front::sayWord("singer")) cut2 += (s.syllable ? "." : "") + s.name;
  expect(cut2 == ".SIHNG.ER" && cut.find(".STR") != std::string::npos, "syllables: as many consonants as may start one, and never NG");
}

void testReading() {
  struct Case {
    const char* text;
    const char* want;
  };
  const Case cases[] = {
      {"0", "zero"}, {"42", "forty two"}, {"1,200", "one thousand two hundred"}, {"1000000", "one million"}, {"3.75", "three point seven five"}, {"-6 dB", "minus six decibels"},
      {"2026", "twenty twenty six"}, {"1905", "nineteen oh five"}, {"2000", "two thousand"}, {"2007", "two thousand seven"}, {"1900", "nineteen hundred"}, {"2026.5", "two thousand twenty six point five"},
      {"1st 2nd 3rd 21st 40th 12th", "first second third twenty first fortieth twelfth"}, {"3:45", "three forty five"}, {"3:00", "three o'clock"}, {"3:05", "three oh five"},
      {"$1", "one dollar"}, {"$3.50", "three dollars fifty"}, {"\xE2\x82\xAC""5", "five euros"}, {"5\xE2\x82\xAC", "five euros"}, {"\xC2\xA3""20", "twenty pounds"}, {"50%", "fifty percent"},
      {"120bpm", "one hundred twenty b p m"}, {"44.1 kHz", "forty four point one kilohertz"}, {"80s", "eighties"}, {"0800", "zero eight zero zero"}, {"12345678901234567", "one two three four five six seven eight nine zero one two three four five six seven"},
      {"Dr. Smith vs. Mr. Jones", "doctor smith versus mister jones"}, {"e.g. this", "for example this"}, {"R&B", "r and b"}, {"a USB cable", "a u s b cable"}, {"5 a.m. today", "five ay m today"},
      {"HELLO WORLD", "hello world"}, {"say HELLO", "say hello"}, {"caf\xC3\xA9 na\xC3\xAFve", "cafe naive"}, {"Fran\xC3\xA7ois \xC5\x81\xC3\xB3""d\xC5\xBA", "francois lodz"},
      {"don\xE2\x80\x99t", "don't"}, {"well-known", "well known"}, {"and/or", "and or"}, {"this_is_one", "this is one"}, {"(quietly) now", "quietly now"}};
  for (const Case& c : cases) {
    const std::string got = said(c.text);
    if (got != c.want) std::printf("  \"%s\": \"%s\"\n", c.text, got.c_str());
    expect(got == c.want, (std::string("reading: ") + c.text).c_str());
  }
  const auto one = front::analyse("this_is_one");
  expect(one.words.size() == 1 && one.words[0].text == "this_is_one", "reading: joined words are one word");
  const auto m = front::analyse("high(3) low (-2) odd(99) x(1)(2)");
  expect(m.words.size() == 5 && m.words[0].semis == 3 && m.words[1].semis == -2 && !m.words[2].marked && m.marks.size() == 4 && !m.marks[2].valid, "reading: pitch marks, as engine 1 reads them");
  const auto s = front::analyse("say [G R IH1 D L AY2 N] now [G R QQ]");
  expect(s.words.size() == 6 && sounds(s.words[1].sounds) == "G R IH1 D L AY2 N", "reading: sounds written out are said; what are not sounds is read as text");
  front::Options o;
  o.userWords["skrillo"] = "S K R IH1 L OW";
  o.userWords["usb"] = "Y UW1 S B IY";
  const auto u = front::analyse("a Skrillo USB", o);
  expect(sounds(u.words[1].sounds) == "S K R IH1 L OW" && sounds(u.words[2].sounds) == "Y UW1 S B IY", "reading: the user's own words come first");
  const std::string mixed = "one \xE6\x97\xA5\xE6\x9C\xAC two";
  const auto x = front::analyse(mixed);
  expect(x.words.size() == 2 && x.unsaid.size() == 1 && mixed.substr(x.unsaid[0].begin, x.unsaid[0].end - x.unsaid[0].begin) == "\xE6\x97\xA5\xE6\x9C\xAC", "reading: another script is reported, not said");
  expect(front::findLanguage("en") == &front::english() && !front::findLanguage("xx"), "languages: English is there, an unknown one is not");
}

double length(const front::Said& w) {
  double t = 0;
  for (const auto& s : w.sounds) t += s.seconds;
  return t;
}
const front::Sound& mainVowel(const front::Said& w) {
  for (const auto& s : w.sounds)
    if (s.stress == 1) return s;
  return w.sounds.front();
}
void testMelody() {
  const auto end = [](const char* t) { return front::analyse(t).words.back().sounds.back().to; };
  const auto start = [](const char* t) { return front::analyse(t).words.front().sounds.front().from; };
  expect(end("You are ready.") < start("You are ready.") - 2, "melody: a statement ends low");
  expect(end("You are ready?") > end("You are ready.") + 5, "melody: a question that asks yes or no ends high");
  expect(end("Why are you here?") < start("Why are you here?") - 1, "melody: a question with why, who or what ends like a statement");
  const auto comma = front::analyse("When it rains, we play.");
  expect(comma.words[2].sounds.back().to > front::analyse("When it rains.").words[2].sounds.back().to + 2, "melody: before a comma it goes on");
  expect(comma.words[2].pause > 0.1 && comma.words[4].pause > comma.words[2].pause && comma.words[0].pause == 0, "timing: a full stop pauses longer than a comma");
  const auto two = front::analyse("The band plays the band.");
  expect(length(two.words[4]) > length(two.words[1]) * 1.12, "timing: the last word of a phrase is longer");
  const auto w = front::analyse("Give the record to a friend of mine.");
  expect(w.words[1].weak && w.words[4].weak && !w.words[2].weak && length(w.words[1]) < 0.2, "timing: small words are light");
  const auto r = front::sayWord("banana");
  expect(r[3].stress == 1 && r[1].stress == 0, "stress: banana on its middle");
  const auto ban = front::analyse("banana split").words[0];
  expect(ban.sounds[3].seconds > ban.sounds[1].seconds * 1.4, "timing: a stressed vowel is longer than a weak one");
  expect(mainVowel(front::analyse("one bead here").words[1]).seconds > mainVowel(front::analyse("one beat here").words[1]).seconds * 1.15, "timing: a vowel is longer in bead than in beat");
  bool joins = true;
  for (const char* t : {"Hello, I am Gridline.", "Is it ready? Yes! It works (3) well", "one two three four"}) {
    const auto u = front::analyse(t);
    const front::Sound* prev = nullptr;
    for (const auto& x : u.words) {
      for (const auto& s : x.sounds) {
        if (prev) joins = joins && std::fabs(prev->to - s.from) < 1e-9;
        prev = &s;
      }
      if (x.pause > 0) prev = nullptr;
    }
  }
  expect(joins, "melody: no jumps inside a phrase");
  expect(joined({sounds(front::analyse("the apple").words[0].sounds)}) == "DH IY2" && sounds(front::analyse("the band").words[0].sounds) == "DH AH2", "words together: the apple, the band");
}

void testAnyBytes() {
  std::mt19937 rng(4872);
  const std::string some = "abe tio'(1)(-2.5)( ).,:!?_-\n0912$%&[]AH1x\xC3\xA9\xE2\x82\xAC\xE2\x80\x99\xF0\x9F\x98\x80((";
  bool inside = true, fine = true, same = true;
  for (int round = 0; round < 3000; ++round) {
    std::string t;
    const size_t n = rng() % 60;
    for (size_t i = 0; i < n; ++i) t += round % 3 == 0 ? static_cast<char>(rng() & 0xFF) : some[rng() % some.size()];
    const front::Utterance u = front::analyse(t), v = front::analyse(t);
    size_t at = 0;
    for (const auto& w : u.words) {
      inside = inside && w.begin >= at && w.end > w.begin && w.end <= t.size() && w.text == t.substr(w.begin, w.end - w.begin);
      at = w.end;
      for (const auto& s : w.sounds)
        fine = fine && s.seconds > 0.005 && s.seconds < 0.6 && std::isfinite(s.from) && std::isfinite(s.to) && std::fabs(s.from) < 24 && std::fabs(s.to) < 24;
    }
    for (const auto& m : u.marks) inside = inside && m.begin < m.end && m.end <= t.size();
    for (const auto& m : u.unsaid) inside = inside && m.begin < m.end && m.end <= t.size();
    same = same && u.words.size() == v.words.size();
  }
  expect(inside, "any bytes: words, marks and what cannot be said lie inside the text, in order");
  expect(fine, "any bytes: lengths and pitches are sensible");
  expect(same, "any bytes: the same text reads the same twice");
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k487_speech_text");
  testWords();
  testEndings();
  testReading();
  testMelody();
  testAnyBytes();
  return finish();
}
