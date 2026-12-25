// K-603 slice 1: words on notes. A line becomes one syllable for each note, the syllables are the ones that are sung, a note's
// word lives through the edits notes go through, and a song without words is written as it always was.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "../Check.h"
#include "../../src/core/Document.h"
#include "../../src/core/MenuOps.h"
#include "../../src/core/NoteBend.h"
#include "../../src/core/NoteTools.h"
#include "../../src/core/Project.h"
#include "../../src/core/SingWords.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Render.h"

using namespace gl;

namespace {

std::string split(const std::string& line, const singing::OwnWords& own = {}) {
  std::string s;
  bool on = false;
  for (const NoteWord& w : singing::pieces(line, own)) {
    if (!s.empty()) s += on ? "|" : " ";
    s += w.text, on = w.goesOn;
  }
  return s;
}
void splits(const char* line, const char* want, const singing::OwnWords& own = {}) {
  const std::string got = split(line, own);
  expect(got == want, (std::string("\"") + line + "\" is " + want + (got == want ? "" : ", not " + got)).c_str());
}
std::string sung(const std::string& line, const singing::OwnWords& own = {}) {
  std::string s;
  for (const singing::Sung& x : singing::pronounce(singing::pieces(line, own), own)) s += (s.empty() ? "" : " / ") + (x.holds ? std::string("-") : singing::shown(x));
  return s;
}
void sings(const char* line, const char* want, const singing::OwnWords& own = {}) {
  const std::string got = sung(line, own);
  expect(got == want, (std::string("\"") + line + "\" sings " + want + (got == want ? "" : ", not " + got)).c_str());
}
std::vector<Note> tune(int n, Tick len = 96) {
  std::vector<Note> v;
  for (int i = 0; i < n; ++i) v.push_back(Note(i * len, len, 60 + i, 100));
  return v;
}
std::string words(const std::vector<Note>& v) {
  std::string s;
  for (const Note& n : v) s += (s.empty() ? "" : " ") + (n.word.empty() ? std::string("(none)") : n.word.text + (n.word.goesOn ? "~" : ""));
  return s;
}

void testSplit() {
  splits("morning is slow", "mor|ning is slow");
  splits("the river runs low", "the ri|ver runs low");
  splits("happy little rocket", "hap|py lit|tle rock|et");
  splits("something", "some|thing");
  splits("leave the light on", "leave the light on");
  splits("walked used wanted", "walked used wan|ted");
  splits("lion science create", "li|on sci|ence cre|ate");
  splits("table people candle troubles apple", "ta|ble peo|ple can|dle trou|bles ap|ple");
  splits("someone didn't fire", "some|one did|n't fire");
  splits("crying playing beyond recipe", "cry|ing play|ing bey|ond re|ci|pe");
  splits("Yesterday, all my troubles!", "Yes|ter|day, all my trou|bles!");
  splits("mother father together", "mo|ther fa|ther to|ge|ther");
  splits("you'll don't", "you'll don't");
  splits("queen quiet", "queen qui|et");
  splits("riv-er", "riv|er");
  splits("low - - so", "low - - so");
  splits("low -- so", "low - - so");
  splits("one\ntwo\n\n  three", "one two three");
  splits("", "");
  splits(" , ! ", "");
  splits("wait ...", "wait...");
  splits("caf\xC3\xA9", "caf\xC3\xA9");
  splits("river River, RIVER", "riv|er Riv|er, RIV|ER", {{"river", "riv-er", ""}});
}

void testSounds() {
  sings("morning", "m ao r / n ih ng");
  sings("river", "r ih / v er");
  sings("riv-er", "r ih / v er");
  sings("low - so", "l ow / - / s ow");
  sings("ri- ver", sung("ri- ver").c_str());
  sings("gridline", "g r ih d / l ay n", {{"gridline", "", "G R IH1 D L AY2 N"}});
  // A whole word on one note, and more notes than syllables.
  std::vector<NoteWord> w(1);
  w[0].text = "river";
  expect(singing::shown(singing::pronounce(w)[0]) == "r ih v er", "two syllables on one note are sung on it");
  w[0].text = "mo", w[0].goesOn = true;
  NoteWord on;
  on.text = "o", on.goesOn = true;
  w.push_back(on);
  on.text = "on", on.goesOn = false;
  w.push_back(on);
  const auto p = singing::pronounce(w);
  expect(!p[0].holds && p[0].onset.size() == 1, "\"mo|o|on\": the first note starts the word");
  expect(p[2].holds || !p[2].body.empty(), "and the last has something to sing");
  NoteWord none;
  const auto q = singing::pronounce({none, none});
  expect(!q[0].holds && singing::shown(q[0]) == "aa" && q[1].holds, "notes without words sing \"ah\", and go on with it");
  NoteWord own;
  own.text = "read", own.sounds = "R EH1 D";
  expect(singing::shown(singing::pronounce({own})[0]) == "r eh d", "a note's own sounds win");
  own.sounds = "nonsense";
  expect(singing::shown(singing::pronounce({own})[0]) == singing::shown(singing::pronounce(singing::pieces("read"))[0]), "sounds that are none are left aside");
}

void testSpread() {
  auto v = tune(6);
  auto r = singing::spread(v, {0, 1, 2, 3, 4, 5}, "the river runs low");
  expect(words(v) == "the ri~ ver runs low (none)" && r.notes == 5 && r.left == 0 && r.rest.empty(), "a line over more notes than it needs: the last keeps what it had");
  std::vector<NoteWord> w;
  for (const Note& n : v) w.push_back(n.word);
  expect(singing::lineOf(w) == "the ri-ver runs low", "and the line can be read back");
  expect(split(singing::lineOf(w)) == split("the river runs low"), "to the same pieces");
  v = tune(2);
  r = singing::spread(v, {1, 0}, "the river runs low");
  expect(words(v) == "the ri~" && r.left == 3 && r.rest == "ver runs low", "more words than notes: the rest is told");
  v = tune(3);
  v[1].start = 0;  // two notes together
  r = singing::spread(v, {0, 1, 2}, "so low");
  expect(words(v) == "so so low" && r.notes == 2, "notes that start together sing the same word");
  v = tune(3);
  v[1].slide = true;
  singing::spread(v, {0, 1, 2}, "so low");
  expect(words(v) == "so (none) low", "a slide note sings nothing of its own");
}

void testEdits() {
  auto v = tune(2);
  singing::spread(v, {0, 1}, "river");
  {
    std::vector<Note> x = v;
    std::vector<bool> sel(2, true);
    ops::chop(x, sel, 48);
    expect(words(x) == "ri~ - ver -", "chopped: the first part keeps the word, the next hold it");
    std::vector<NoteWord> w;
    for (const Note& n : x) w.push_back(n.word);
    const auto p = singing::pronounce(w);
    expect(p[1].holds && p[3].holds && singing::shown(p[2]) == "v er", "and it is still one word");
    for (Note& n : x) n.pitch = 60;
    sel.assign(4, true);
    ops::glue(x, sel);
    expect(words(x) == "river", "glued again: the word is whole");
  }
  {
    Note left = v[0], right = v[0];
    bend::split(v[0], 48, left, right);
    expect(left.word == v[0].word && right.word.text == "-" && !right.word.goesOn, "sliced: the same");
    Note plain(0, 96, 60, 100), a = plain, b = plain;
    bend::split(plain, 48, a, b);
    expect(b.word.empty(), "a note without a word gives two without one");
  }
  NoteWord t{"ri", "R IH1", true};
  singing::setText(t, "ri");
  expect(t == NoteWord{"ri", "R IH1", true}, "the same text typed again changes nothing");
  singing::setText(t, "  sil\n");
  expect(t == NoteWord{"sil", "", true}, "another text: trimmed, sounds made by hand are gone, the word still goes on");
  singing::setText(t, "the \t end");
  expect(t.text == "the end", "two words on one note stay two words");
  singing::setText(t, "-");
  expect(t == NoteWord{"-", "", false}, "a hold goes on in nothing");
  std::string longText(singing::kMaxText - 1, 'a');
  singing::setText(t, longText + "\xC3\xA9");
  expect(t.text == longText, "a text that is too long is cut between two characters");
  singing::setText(t, " ");
  expect(t == NoteWord{}, "nothing typed: no word");
  NoteWord a, b;
  a.text = "so", b.text = "low";
  expect(singing::glued(a, b).text == "so low", "two words made one note stay two words");
  a.sounds.assign(200, 'S'), b.sounds.assign(200, 'S');
  expect(singing::glued(a, b).sounds.empty(), "sounds made by hand that are too long together: said as written");
}

void testSong() {
  Song s = makeEmptySong();
  Pattern p;
  p.id = s.allocateId();
  Channel c;
  c.id = s.allocateId(), c.plugin = defaultPluginState("gl.synth");
  s.channels.push_back(c);
  const ObjectId ch = c.id;
  p.notes[ch] = tune(3);
  s.patterns.assign(1, p);
  const std::string before = projectToText(s);
  expect(before.find("\"word\"") == std::string::npos && before.find("ownWords") == std::string::npos, "a song without words says nothing of them");
  Song w = s;
  auto& notes = w.patterns.back().notes[ch];
  singing::spread(notes, {0, 1, 2}, "river low");
  notes[2].word.sounds = "L OW1";
  singing::remember(w.ownWords, {"River,", "riv-er", ""});
  singing::remember(w.ownWords, {"gridline", "", "G R IH1 D L AY2 N"});
  Song r;
  std::string err;
  expect(loadProjectText(projectToText(w), "words.gridline", r, &err), "a song with words opens");
  expect(r.patterns.back().notes[ch] == notes && r.ownWords == w.ownWords && r.ownWords[0].word == "river", "with its words and the user's corrections");
  // A line with a very long word, and one with very many signs apart from their word: each note's text can be read back.
  for (const std::string& line : {std::string("low a") + [] {
         std::string s;
         for (int i = 0; i < 200; ++i) s += "\xC3\xA9";
         return s;
       }(), std::string("low river") + [] {
         std::string s;
         for (int i = 0; i < 300; ++i) s += " !";
         return s;
       }()}) {
    Song l = s;
    auto& ln = l.patterns.back().notes[ch];
    singing::spread(ln, {0, 1, 2}, line);
    Song back;
    expect(!ln[1].word.text.empty() && loadProjectText(projectToText(l), "long.gridline", back, &err), "a line with a very long text: the song opens");
    expect(back.patterns.back().notes[ch] == ln, "with the same words");
    bool whole = true;
    for (const Note& n : ln)
      for (size_t i = 0; i < n.word.text.size(); ++i)
        if (n.word.text[i] == '\xC3' && (i + 1 == n.word.text.size() || n.word.text[i + 1] != '\xA9')) whole = false;
    expect(whole, "and no character cut in two");
  }
  singing::remember(w.ownWords, {"river", "", ""});
  expect(w.ownWords.size() == 1, "a correction can be taken back");
  Document d(s);
  d.editSong("words", [&](Song& x) { x = w; });
  expect(d.song().ownWords == w.ownWords && d.song().patterns.back().notes.at(ch) == notes, "an edit takes them");
  d.undo();
  expect(d.song().ownWords.empty() && projectToText(d.song()) == before, "and undo gives the song back as it was");

  // Each by itself: a note's word, then the song's own word list.
  Document u(s);
  const ObjectId pat = s.patterns.back().id;
  const auto wordOf = [&] { return u.song().pattern(pat)->notes.at(ch)[0].word; };
  u.editSong("word", [&](Song& x) { x.pattern(pat)->notes.at(ch)[0].word.text = "low"; });
  u.editSong("word", [&](Song& x) { x.pattern(pat)->notes.at(ch)[0].word = {"high", "HH AY1", false}; });
  expect(wordOf() == NoteWord{"high", "HH AY1", false}, "(a note's word is changed)");
  u.undo();
  expect(wordOf() == NoteWord{"low", "", false}, "undo of a note's word gives the word it had");
  u.undo();
  expect(wordOf().empty() && projectToText(u.song()) == before, "undo again: no word");
  u.redo();
  u.redo();
  expect(wordOf() == NoteWord{"high", "HH AY1", false}, "redo gives both back");
  const std::string worded = projectToText(u.song());
  u.editSong("own word", [&](Song& x) { singing::remember(x.ownWords, {"river", "riv-er", ""}); });
  u.editSong("own word", [&](Song& x) { singing::remember(x.ownWords, {"river", "ri-ver", ""}); });
  u.undo();
  expect(u.song().ownWords.size() == 1 && u.song().ownWords[0].split == "riv-er", "undo of a change in the song's word list gives the entry it had");
  u.undo();
  expect(u.song().ownWords.empty() && projectToText(u.song()) == worded, "undo again: the list is empty, the notes keep their words");
  u.redo();
  expect(u.song().ownWords.size() == 1 && wordOf().text == "high", "redo puts the entry back");
}

// A song with a Voice channel where Voice is not offered (it is held back): kept as it is, and silent.
void testHeld() {
  expect(!createGenerator(singing::kVoiceType), "(Voice is held here)");
  Song s = makeEmptySong();
  Channel c;
  c.id = s.allocateId(), c.name = "Singer", c.plugin.type = singing::kVoiceType, c.mixerTrack = s.masterId();
  for (int i = 0; i < 16; ++i) c.plugin.params.push_back(static_cast<float>(i) * 0.37f - 1.0f);
  s.channels.push_back(c);
  Pattern p;
  p.id = s.allocateId();
  p.notes[c.id] = tune(3);
  singing::spread(p.notes[c.id], {0, 1, 2}, "river low");
  s.patterns.assign(1, p);
  Clip k;
  k.id = s.allocateId(), k.pattern = p.id, k.length = 384;
  s.playlist.push_back(k);
  const std::string text = projectToText(s);
  Song r;
  std::string err;
  expect(loadProjectText(text, "held.gridline", r, &err) && r.channels.size() == 1 && r.channels[0].plugin == c.plugin, "a song with Voice opens where it is held, its settings as saved");
  expect(projectToText(r) == text, "and is saved the same to the byte");
  RenderJob job;
  const RenderResult out = renderAudio(r, job);
  float peak = 0;
  for (size_t i = 0; i < out.audio.frames; ++i) peak = std::max({peak, std::fabs(out.audio.at(0, i)), std::fabs(out.audio.at(1, i))});
  expect(out.error.empty() && out.audio.frames > 0 && peak == 0, "it plays silence");
}

}  // namespace

int main() {
  testSplit();
  testSounds();
  testSpread();
  testEdits();
  testSong();
  testHeld();
  return finish();
}
