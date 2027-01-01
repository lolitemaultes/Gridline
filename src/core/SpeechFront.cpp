// Gridline - K-487 phase 2: see SpeechFront.h. Reading the text, syllables, timing and melody; the language itself is in
// SpeechEnglish.cpp. The numbers here are Gridline's own, chosen by ear and measurement.
#include "SpeechFront.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace gl::speech::front {

namespace {

// A sound's usual length (seconds), how far it can shrink, and what it is.
struct Kind {
  bool vowel = false;
  double seconds = 0.07, least = 0.03;
};
const std::map<std::string, Kind>& kinds() {
  static const std::map<std::string, Kind> k = {
      {"IY", {true, .135, .055}}, {"IH", {true, .095, .040}}, {"EH", {true, .110, .050}}, {"AE", {true, .150, .070}}, {"AA", {true, .155, .070}},
      {"AO", {true, .155, .070}}, {"UH", {true, .100, .045}}, {"UW", {true, .135, .055}}, {"AH", {true, .100, .038}}, {"ER", {true, .140, .060}},
      {"EY", {true, .165, .080}}, {"AY", {true, .185, .090}}, {"OW", {true, .170, .080}}, {"AW", {true, .190, .095}}, {"OY", {true, .200, .100}},
      {"M", {false, .070, .045}}, {"N", {false, .065, .035}}, {"NG", {false, .080, .050}}, {"L", {false, .065, .040}}, {"R", {false, .065, .040}},
      {"W", {false, .065, .045}}, {"Y", {false, .055, .035}}, {"S", {false, .110, .060}}, {"SH", {false, .110, .065}}, {"F", {false, .100, .060}},
      {"TH", {false, .095, .055}}, {"Z", {false, .080, .045}}, {"ZH", {false, .080, .050}}, {"V", {false, .065, .040}}, {"DH", {false, .050, .030}},
      {"HH", {false, .065, .035}}, {"P", {false, .090, .055}}, {"T", {false, .080, .045}}, {"K", {false, .090, .055}}, {"B", {false, .070, .045}},
      {"D", {false, .060, .035}}, {"G", {false, .070, .045}}, {"CH", {false, .125, .080}}, {"JH", {false, .095, .060}}};
  return k;
}
bool voiceless(const std::string& p) {
  return p == "P" || p == "T" || p == "K" || p == "F" || p == "TH" || p == "S" || p == "SH" || p == "CH" || p == "HH";
}

// One character of the text: its code point and bytes (a broken byte is itself, one byte long).
char32_t readChar(const std::string& t, size_t i, size_t& len) {
  const auto b = [&](size_t k) { return k < t.size() ? static_cast<unsigned char>(t[k]) : 0u; };
  const unsigned c = b(i);
  const auto more = [&](size_t k) { return (b(k) & 0xC0u) == 0x80u; };
  len = 1;
  if (c < 0x80) return c;
  if ((c & 0xE0u) == 0xC0u && more(i + 1)) return len = 2, ((c & 0x1Fu) << 6) | (b(i + 1) & 0x3Fu);
  if ((c & 0xF0u) == 0xE0u && more(i + 1) && more(i + 2)) return len = 3, ((c & 0x0Fu) << 12) | ((b(i + 1) & 0x3Fu) << 6) | (b(i + 2) & 0x3Fu);
  if ((c & 0xF8u) == 0xF0u && more(i + 1) && more(i + 2) && more(i + 3))
    return len = 4, ((c & 0x07u) << 18) | ((b(i + 1) & 0x3Fu) << 12) | ((b(i + 2) & 0x3Fu) << 6) | (b(i + 3) & 0x3Fu);
  return 0xFFFD;
}
// A Latin letter without its accent, as plain letters; "" when it is none.
std::string plainLetters(char32_t c) {
  if (c < 0x80) return std::isalpha(static_cast<int>(c)) ? std::string(1, static_cast<char>(c)) : std::string();
  static const std::map<char32_t, const char*> one = {{0xC6, "AE"}, {0xE6, "ae"}, {0xD0, "D"}, {0xF0, "d"}, {0xD8, "O"}, {0xF8, "o"}, {0xDE, "Th"}, {0xFE, "th"},
                                                      {0xDF, "ss"}, {0x152, "OE"}, {0x153, "oe"}, {0x141, "L"}, {0x142, "l"}, {0x131, "i"}};
  if (const auto it = one.find(c); it != one.end()) return it->second;
  // U+00C0..U+00FF and U+0100..U+017F by their order in Unicode ('.': none of ours)
  static const char latin1[] = "AAAAAA.CEEEEIIII.NOOOOO..UUUUY..aaaaaa.ceeeeiiii.nooooo..uuuuy.y";
  static const char extA[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOo..RrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
  char r = '.';
  if (c >= 0xC0 && c <= 0xFF) r = latin1[c - 0xC0];
  else if (c >= 0x100 && c <= 0x17F) r = extA[c - 0x100];
  return r == '.' ? std::string() : std::string(1, r);
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
bool digit(char c) { return c >= '0' && c <= '9'; }

// ---- timing and melody ---------------------------------------------------------------------------------------------

double pauseOf(After a) {
  switch (a) {
    case After::Comma: return 0.20;
    case After::Stop: return 0.42;
    case After::Question: return 0.45;
    case After::Exclaim: return 0.42;
    case After::Line: return 0.50;
    case After::Nothing: break;
  }
  return 0;
}

void timeWord(Said& w, bool phraseEnd) {
  std::vector<Sound>& s = w.sounds;
  size_t syllables = 0, lastVowel = 0;
  for (size_t i = 0; i < s.size(); ++i)
    if (isVowel(s[i].name)) ++syllables, lastVowel = i;
  for (size_t i = 0; i < s.size(); ++i) {
    const auto it = kinds().find(s[i].name);
    if (it == kinds().end()) continue;
    const Kind& k = it->second;
    double f = 1.0;
    if (k.vowel) {
      f *= s[i].stress == 1 ? 1.0 : s[i].stress == 2 ? 0.85 : 0.62;
      if (syllables > 1) f *= syllables > 3 ? 0.80 : 0.88;  // long words are said quicker
      if (i + 1 < s.size() && !s[i + 1].syllable && !isVowel(s[i + 1].name)) f *= voiceless(s[i + 1].name) ? 0.80 : 1.08;  // "beat", "bead"
      else if (i + 1 == s.size() && s[i].stress) f *= 1.12;  // an open end
    } else {
      const bool c0 = i > 0 && !isVowel(s[i - 1].name), c1 = i + 1 < s.size() && !isVowel(s[i + 1].name);
      if (c0 || c1) f *= c0 && c1 ? 0.65 : 0.78;  // clusters
      if (s[i].syllable && i + 1 < s.size() && s[i + 1].stress == 1) f *= 1.10;
    }
    if (w.weak) f *= 0.72;
    if (phraseEnd && i >= lastVowel) f *= k.vowel ? 1.40 : 1.20;  // the end of a phrase slows down
    s[i].seconds = k.least + std::max(0.0, k.seconds - k.least) * f;
    if (f > 1.0) s[i].seconds = k.seconds * f;
  }
}

// One phrase, [a, b): the line falls slowly, the main syllables of its strong words stand out (the last one most), and its end
// says what it is: down for a statement, up for a question that asks yes or no, a small lift where it goes on.
void melody(std::vector<Said>& w, size_t a, size_t b, bool asks) {
  std::vector<size_t> strong;
  for (size_t i = a; i < b; ++i)
    if (!w[i].weak) strong.push_back(i);
  if (strong.empty() && b > a) strong.push_back(b - 1);
  double all = 0;
  for (size_t i = a; i < b; ++i)
    for (const Sound& s : w[i].sounds) all += s.seconds;
  if (all <= 0) return;
  const After end = w[b - 1].after;
  const double fall = std::min(3.5, 1.2 + all);  // semitones over the phrase
  double at = 0;
  const auto line = [&](double t) { return 1.0 - fall * t / all; };
  for (size_t i = a; i < b; ++i) {
    const auto rank = std::find(strong.begin(), strong.end(), i);
    const bool nucleus = rank != strong.end() && rank + 1 == strong.end();
    double lift = rank == strong.end() ? 0.0 : nucleus ? 3.4 : (rank - strong.begin()) % 2 == 0 ? 2.6 : 1.9;
    if (end == After::Exclaim) lift *= 1.4;
    bool past = false;  // after the word's main syllable
    for (Sound& s : w[i].sounds) {
      s.from = line(at);
      at += s.seconds;
      s.to = line(at);
      if (isVowel(s.name)) {
        if (s.stress == 1) s.from += lift * 0.55, s.to += lift, past = true;
        else if (s.stress == 2) s.from += lift * 0.35, s.to += lift * 0.35;
        else if (past) s.from += lift * 0.4, s.to += 0;
      } else if (!past) s.from += lift * 0.3, s.to += lift * 0.5;
      if (s.stress == 1 && nucleus) {
        if (asks) s.from -= lift, s.to -= lift * 0.4;           // low, then up to the end
        else if (end != After::Comma) s.from += lift * 0.45, s.to -= lift * 0.9;  // the fall on the last main syllable
      }
    }
  }
  // the end itself, over everything after the last main syllable
  std::vector<Sound>& last = w[b - 1].sounds;
  size_t from = 0;
  for (size_t k = 0; k < last.size(); ++k)
    if (last[k].stress == 1) from = k;
  double span = 0, t = 0;
  for (size_t k = from; k < last.size(); ++k) span += last[k].seconds;
  const double tail = asks ? 6.5 : end == After::Comma ? 1.8 : -2.4;
  for (size_t k = from; k < last.size() && span > 0; ++k) {
    last[k].from += tail * t / span;
    t += last[k].seconds;
    last[k].to += tail * t / span;
  }
  // no jumps inside the phrase: a sound starts where the one before it ended
  double prev = w[a].sounds.empty() ? 0 : w[a].sounds.front().from;
  for (size_t i = a; i < b; ++i)
    for (Sound& s : w[i].sounds) s.from = prev, prev = s.to;
}

bool asksOpenly(const std::string& w) {  // these questions end like a statement
  static const char* const q[] = {"who", "what", "when", "where", "why", "how", "which", "whose", "whom"};
  return std::any_of(std::begin(q), std::end(q), [&](const char* x) { return w == x; });
}

void prosody(std::vector<Said>& w) {
  for (size_t a = 0; a < w.size();) {
    size_t b = a;
    while (b < w.size() && w[b].after == After::Nothing) ++b;
    b = std::min(b + 1, w.size());
    for (size_t i = a; i < b; ++i) timeWord(w[i], i + 1 == b);
    const bool open = !w[a].words.empty() && asksOpenly(w[a].words.front());
    melody(w, a, b, w[b - 1].after == After::Question && !open);
    w[b - 1].pause = pauseOf(w[b - 1].after);
    a = b;
  }
}

}  // namespace

bool isVowel(const std::string& name) {
  const auto it = kinds().find(name);
  return it != kinds().end() && it->second.vowel;
}

bool readSounds(const std::string& text, std::vector<Sound>& out) {
  std::vector<Sound> got;
  std::istringstream ss(text);
  std::string p;
  size_t vowels = 0, stressed = 0;
  while (ss >> p) {
    Sound s;
    for (char& c : p) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (p.size() > 1 && p.back() >= '0' && p.back() <= '2') s.stress = p.back() - '0', p.pop_back();
    s.name = p;
    if (!kinds().count(p) || (s.stress && !isVowel(p))) return false;
    vowels += isVowel(p), stressed += s.stress == 1;
    got.push_back(s);
  }
  if (got.empty()) return false;
  if (!stressed && vowels)  // none marked: the first vowel that is not the weak one
    for (int pass = 0; pass < 2 && !stressed; ++pass)
      for (Sound& s : got)
        if (isVowel(s.name) && (pass || s.name != "AH" || vowels == 1)) {
          s.stress = 1, stressed = 1;
          break;
        }
  out = std::move(got);
  return true;
}

void syllabify(std::vector<Sound>& s, const Language& l) {
  for (Sound& x : s) x.syllable = false;
  if (s.empty()) return;
  s[0].syllable = true;
  size_t prev = s.size();
  for (size_t i = 0; i < s.size(); ++i) {
    if (!isVowel(s[i].name)) continue;
    if (prev != s.size()) {  // as many consonants before the vowel as may start a syllable
      size_t at = i;
      while (at > prev + 1 && s[at - 1].name != "NG") {
        if (at < i && !l.onset(s[at - 1].name, s[at].name)) break;
        if (i - at >= 2 && s[at - 1].name != "S") break;
        --at;
      }
      s[at].syllable = true;
    }
    prev = i;
  }
}

const Language* findLanguage(const std::string& id) { return id == english().id ? &english() : nullptr; }

std::vector<Sound> sayWord(const std::string& word, const Options& o, bool list) {
  const Language& l = o.language ? *o.language : english();
  std::vector<Sound> s;
  bool got = false;
  if (const auto it = o.userWords.find(word); it != o.userWords.end()) got = readSounds(it->second, s);
  if (!got && list) got = l.known(word, s);
  if (!got) got = l.parts(word, s);
  if (!got) s.clear(), l.rules(word, s);
  syllabify(s, l);
  return s;
}

Utterance analyse(const std::string& text, const Options& o) {
  const Language& l = o.language ? *o.language : english();
  Utterance u;
  // Letters in capitals are spelled out ("a USB cable"), but not when the whole text shouts.
  bool small = false;
  for (char c : text) small = small || (c >= 'a' && c <= 'z');

  bool open = false;  // the last word still takes letters ("joined_words")
  std::string token;
  const auto say = [&] {
    if (token.empty()) return;
    bool caps = small && token.size() > 1;
    for (char c : token) caps = caps && !(c >= 'a' && c <= 'z');
    const auto exact = o.userWords.find(lower(token));
    for (const std::string& w : exact != o.userWords.end() ? std::vector<std::string>{lower(token)} : l.spell(token, caps)) {
      const std::vector<Sound> s = sayWord(w, o);
      u.words.back().words.push_back(w);
      u.words.back().sounds.insert(u.words.back().sounds.end(), s.begin(), s.end());
    }
    token.clear();
  };
  const auto start = [&](size_t at) {
    if (open) return;
    open = true;
    Said w;
    w.begin = at;
    u.words.push_back(w);
  };
  const auto finish = [&](size_t at) {
    if (!open) return;
    say();
    open = false;
    Said& w = u.words.back();
    w.end = at, w.text = text.substr(w.begin, at - w.begin);
    w.weak = w.words.size() == 1 && l.weak(w.words[0]);
  };
  const auto after = [&](After a) {
    if (!u.words.empty() && static_cast<int>(a) > static_cast<int>(u.words.back().after)) u.words.back().after = a;
  };

  size_t len = 1;
  for (size_t i = 0; i < text.size(); i += len) {
    const char32_t c = readChar(text, i, len);
    const char ch = c < 0x80 ? static_cast<char>(c) : '\0';
    const char next = i + len < text.size() ? text[i + len] : '\0';
    const bool nextLetter = std::isalpha(static_cast<unsigned char>(next)) != 0;
    if (const std::string p = plainLetters(c); !p.empty()) {
      // "3rd", "80s", "120bpm": what belongs to the number, and what is a word of its own
      start(i), token += p;
    } else if (digit(ch)) {
      if (!token.empty() && std::isalpha(static_cast<unsigned char>(token.back()))) say();  // "K3"
      start(i), token += ch;
    } else if ((ch == '\'' || c == 0x2019) && open && nextLetter) {
      token += '\'';
    } else if ((ch == '.' || ch == ',' || ch == ':') && digit(next) && !token.empty() && digit(token.back())) {
      token += ch;
    } else if (ch == '.' && open && token.size() == 1 && nextLetter) {
      token += ch;  // "e.g."
    } else if (ch == '.' && open && std::isalpha(static_cast<unsigned char>(token.empty() ? ' ' : token.back())) && token.find('.') != std::string::npos) {
      finish(i);  // the last point of "e.g." ends no sentence
    } else if (ch == '.' && open && !token.empty() && l.spell(token + ".", false).size() == 1 && l.spell(token + ".", false)[0] != lower(token)) {
      token += ch;  // "Dr."
    } else if ((ch == '$' || c == 0x20AC || c == 0xA3) && (digit(next) || (open && !token.empty() && digit(token.back())))) {
      const char sign = ch == '$' ? '$' : c == 0x20AC ? kEuro : kPound;  // (the sign first, wherever it stood)
      if (digit(next)) finish(i), start(i), token = sign;
      else token = sign + token;
    } else if (ch == '%' && open && !token.empty() && digit(token.back())) {
      token += ch;
    } else if (ch == '-' && !open && digit(next) && (i == 0 || text[i - 1] == ' ')) {
      start(i), token += ch;
    } else if (ch == '&' || ch == '+' || ch == '=' || ch == '@' || ch == '#' || ch == '%' || c == 0xB0) {
      finish(i);
      start(i), token = c == 0xB0 ? std::string("deg") : std::string(1, ch);
      finish(i + len);
    } else if (ch == '_' && open) {
      say();  // joined: the next letters go on in the same word
    } else if (ch == '[' && text.find(']', i) != std::string::npos) {  // sounds, written out: "[G R IH1 D]"
      const size_t close = text.find(']', i);
      std::vector<Sound> s;
      finish(i);
      if (readSounds(text.substr(i + 1, close - i - 1), s)) {
        start(i);
        syllabify(s, l);
        u.words.back().sounds = s;
        len = close + 1 - i;
        finish(close + 1);
      }
    } else if (ch == '(') {
      finish(i);
      bool mark = !u.words.empty() && !u.words.back().marked;
      if (mark)
        for (size_t k = u.words.back().end; k < i; ++k) mark = mark && (text[k] == ' ' || text[k] == '\t');
      if (!mark) continue;  // an ordinary bracket: what is inside is spoken
      const size_t close = text.find(')', i + 1), nl = text.find('\n', i + 1);
      Mark m;
      m.begin = i;
      if (close == std::string::npos || (nl != std::string::npos && nl < close)) m.end = nl == std::string::npos ? text.size() : nl;
      else m.end = close + 1, m.valid = markValue(text.substr(i + 1, close - i - 1), m.semis);
      if (m.valid) u.words.back().semis = m.semis, u.words.back().marked = true;
      u.marks.push_back(m);
      len = m.end - i;
    } else {
      const bool between = open && (ch == '-' || ch == '/') && (nextLetter || digit(next));  // "well-known", "and/or"
      finish(i);
      if (between) continue;
      if (ch == ',' || ch == ';' || ch == ':' || ch == '-' || c == 0x2013 || c == 0x2014) after(After::Comma);
      else if (ch == '.' || c == 0x2026) after(After::Stop);
      else if (ch == '?') after(After::Question);
      else if (ch == '!') after(After::Exclaim);
      else if (ch == '\n') after(After::Line);
      else if (c >= 0x80 && c != 0xA0 && !(c >= 0x2000 && c <= 0x206F)) {
        if (!u.unsaid.empty() && u.unsaid.back().end == i) u.unsaid.back().end = i + len;
        else {
          Mark m;
          m.begin = i, m.end = i + len;
          u.unsaid.push_back(m);
        }
      }
    }
  }
  finish(text.size());
  // A word with nothing to say (a lone sign) keeps its place, silent.
  l.link(u.words);
  if (!u.words.empty() && u.words.back().after == After::Nothing) u.words.back().after = After::Stop, prosody(u.words), u.words.back().after = After::Nothing, u.words.back().pause = 0;
  else prosody(u.words);
  return u;
}

}  // namespace gl::speech::front
