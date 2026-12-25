// Gridline - K-487 phase 2: Speech engine 2's front end: a text becomes words, sounds, stress, timing and a melody.
//   text -> written words (numbers, times, money, short forms and signs become words; accents folded)
//        -> sounds (the user's words, the language's word list, word parts, spelling rules)
//        -> syllables and stress -> length and pitch of every sound.
// Engine 1 (Speech.h) does not use any of it and sounds as it always has. What belongs to one language sits behind
// Language, so another one is another table. Not for the audio thread.
#pragma once
#include <cstddef>
#include <map>
#include <string>
#include <vector>
#include "Speech.h"

namespace gl::speech::front {

// One sound ("AA", "IY", "CH", ...; AH without stress is the weak vowel).
struct Sound {
  std::string name;
  int stress = 0;         // a vowel's: 1 main, 2 lesser, 0 none
  bool syllable = false;  // a syllable starts here
  double seconds = 0;     // at speed 1
  double from = 0, to = 0;  // semitones from the voice's own pitch, at its start and end (intonation 1)
};
enum class After { Nothing, Comma, Stop, Question, Exclaim, Line };  // what follows a word
struct Said {
  size_t begin = 0, end = 0;  // bytes of the text
  std::string text;           // as written
  std::vector<std::string> words;  // as said: "42" is "forty", "two"
  std::vector<Sound> sounds;
  double semis = 0;           // its pitch mark
  bool marked = false;
  bool weak = false;          // a small word said lightly ("the", "of")
  After after = After::Nothing;
  double pause = 0;           // seconds of silence after it, at speed 1
};
struct Utterance {
  std::vector<Said> words;
  std::vector<Mark> marks;
  std::vector<Mark> unsaid;   // bytes this language cannot say (another script), for the dialog to tell
};

inline constexpr char kEuro = '\x01', kPound = '\x02';  // in a token, before its number

struct Language {
  const char* id;
  // The words a token stands for ("3:45": three, forty, five). `shouted`: in capitals within a text that is not.
  std::vector<std::string> (*spell)(const std::string& token, bool shouted);
  bool (*known)(const std::string& word, std::vector<Sound>& out);  // the word list
  void (*rules)(const std::string& word, std::vector<Sound>& out);  // spelling rules, with stress
  bool (*parts)(const std::string& word, std::vector<Sound>& out);  // known words inside it ("walked", "songbook")
  bool (*weak)(const std::string& word);
  void (*link)(std::vector<Said>& words);  // how words change each other ("the apple")
  bool (*onset)(const std::string& a, const std::string& b);  // two consonants that may start a syllable together
};
const Language& english();
const Language* findLanguage(const std::string& id);  // nullptr: not one of ours

struct Options {
  const Language* language = nullptr;               // nullptr: English
  std::map<std::string, std::string> userWords;     // the project's own: "gridline" -> "G R IH1 D L AY2 N"
};
Utterance analyse(const std::string& text, const Options& o = {});

// One lower-case word. `list` false: the word itself is not looked up (its parts still are): how good are the rules?
std::vector<Sound> sayWord(const std::string& word, const Options& o = {}, bool list = true);
// "G R IH1 D" as sounds; false (and nothing) when one of them is not a sound.
bool readSounds(const std::string& s, std::vector<Sound>& out);
bool isVowel(const std::string& name);
void syllabify(std::vector<Sound>& s, const Language& l);

}  // namespace gl::speech::front
