// Gridline - K-487 phase 2: English for Speech engine 2 (SpeechFront.h): numbers and short forms as words, spelling rules,
// word parts, stress. The word list is in SpeechEnglishWords.cpp. Rules and lists were written for Gridline from how English is
// spelled and said (General American); nothing is taken from another program or dictionary.
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <set>
#include <unordered_map>
#include "SpeechEnglishWords.h"
#include "SpeechFront.h"

namespace gl::speech::front {

namespace {

using Words = std::vector<std::string>;

bool digit(char c) { return c >= '0' && c <= '9'; }
bool vowel(char c) { return c && std::strchr("aeiouy", c); }
bool consonant(char c) { return c >= 'a' && c <= 'z' && !vowel(c); }
bool ends(const std::string& w, const char* e) {
  const size_t n = std::strlen(e);
  return w.size() >= n && w.compare(w.size() - n, n, e) == 0;
}

// ---- numbers -------------------------------------------------------------------------------------------------------

const char* const kOnes[] = {"zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve", "thirteen", "fourteen",
                             "fifteen", "sixteen", "seventeen", "eighteen", "nineteen"};
const char* const kTens[] = {"", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"};

void below1000(unsigned n, Words& o) {
  if (n >= 100) o.push_back(kOnes[n / 100]), o.push_back("hundred"), n %= 100;
  if (n >= 20) {
    o.push_back(kTens[n / 10]);
    if (n % 10) o.push_back(kOnes[n % 10]);
  } else if (n) {
    o.push_back(kOnes[n]);
  }
}
void digits(const std::string& d, Words& o) {
  for (char c : d)
    if (digit(c)) o.push_back(kOnes[c - '0']);
}
void cardinal(std::string d, Words& o) {
  d.erase(std::remove(d.begin(), d.end(), ','), d.end());
  if (d.size() > 15 || (d.size() > 1 && d[0] == '0')) return digits(d, o);  // too long, or a code
  unsigned long long n = std::strtoull(d.c_str(), nullptr, 10);
  if (!n) return o.push_back("zero");
  static const char* const big[] = {"", "thousand", "million", "billion", "trillion"};
  std::array<unsigned, 5> part{};
  for (size_t k = 0; k < 5; ++k) part[k] = static_cast<unsigned>(n % 1000), n /= 1000;
  for (size_t k = 5; k-- > 0;)
    if (part[k]) {
      below1000(part[k], o);
      if (k) o.push_back(big[k]);
    }
}
void ordinal(const std::string& d, Words& o) {
  cardinal(d, o);
  static const std::map<std::string, const char*> odd = {{"one", "first"}, {"two", "second"}, {"three", "third"}, {"five", "fifth"},
                                                         {"eight", "eighth"}, {"nine", "ninth"}, {"twelve", "twelfth"}};
  std::string& w = o.back();
  if (const auto it = odd.find(w); it != odd.end()) w = it->second;
  else if (w.back() == 'y') w = w.substr(0, w.size() - 1) + "ieth";
  else w += "th";
}
void year(unsigned n, Words& o) {
  const unsigned hi = n / 100, lo = n % 100;
  if (n >= 2000 && n < 2010) return cardinal(std::to_string(n), o);
  below1000(hi, o);
  if (!lo) o.push_back("hundred");
  else {
    if (lo < 10) o.push_back("oh");
    below1000(lo, o);
  }
}
// "3", "1,200", "3.75", "-2", "2026", "3:45"
void number(const std::string& t, bool plain, Words& o) {
  if (t.empty()) return;
  if (t[0] == '-') return o.push_back("minus"), number(t.substr(1), true, o);
  if (const size_t c = t.find(':'); c != std::string::npos) {
    cardinal(t.substr(0, c), o);
    const std::string rest = t.substr(c + 1);
    if (rest == "00") return o.size() == 1 ? o.push_back("o'clock") : void();
    if (rest.size() == 2 && rest[0] == '0') return o.push_back("oh"), digits(rest.substr(1), o);
    return number(rest, true, o);
  }
  if (const size_t p = t.find('.'); p != std::string::npos) {
    cardinal(t.substr(0, p), o);
    o.push_back("point");
    for (char c : t.substr(p + 1))
      if (c == '.') o.push_back("point");
      else if (digit(c)) o.push_back(kOnes[c - '0']);
    return;
  }
  const unsigned long n = t.size() == 4 ? std::strtoul(t.c_str(), nullptr, 10) : 0;
  if (!plain && n >= 1100 && n < 2100) return year(static_cast<unsigned>(n), o);
  cardinal(t, o);
}

const std::map<std::string, const char*>& shortForms() {
  static const std::map<std::string, const char*> m = {
      {"dr.", "doctor"}, {"mr", "mister"}, {"mr.", "mister"}, {"mrs", "missus"}, {"mrs.", "missus"}, {"ms.", "miz"}, {"st.", "saint"}, {"prof.", "professor"},
      {"jr.", "junior"}, {"sr.", "senior"}, {"vs", "versus"}, {"vs.", "versus"}, {"etc", "et cetera"}, {"etc.", "et cetera"}, {"e.g", "for example"},
      {"i.e", "that is"}, {"no.", "number"}, {"approx.", "approximately"}, {"ft.", "featuring"}, {"feat.", "featuring"}, {"vol.", "volume"},
      {"&", "and"}, {"+", "plus"}, {"=", "equals"}, {"@", "at"}, {"#", "number"}, {"%", "percent"}, {"deg", "degrees"},
      {"bpm", "b p m"}, {"hz", "hertz"}, {"khz", "kilohertz"}, {"db", "decibels"}, {"ms", "milliseconds"}, {"kg", "kilograms"}, {"km", "kilometers"},
      {"cm", "centimeters"}, {"mm", "millimeters"}, {"kb", "kilobytes"}, {"mb", "megabytes"}, {"gb", "gigabytes"}, {"tv", "t v"}, {"dj", "d j"},
      {"mc", "m c"}, {"ok", "o k"}, {"lfo", "l f o"}, {"fx", "f x"}, {"eq", "e q"}, {"cd", "c d"}, {"pc", "p c"}, {"usb", "u s b"}, {"am", "am"}, {"pm", "p m"},
      {"midi", "midi"}, {"diy", "d i y"}, {"id", "i d"}, {"vst", "v s t"}, {"daw", "daw"}, {"nyc", "n y c"}, {"uk", "u k"}};
  return m;
}
void split(const std::string& s, Words& o) {
  size_t a = 0;
  while (a < s.size()) {
    size_t b = s.find(' ', a);
    if (b == std::string::npos) b = s.size();
    o.push_back(s.substr(a, b - a));
    a = b + 1;
  }
}

// Letters by their names (a lone "a" is the small word, its letter is "ay").
void letterNames(const std::string& t, Words& o) {
  for (char c : t)
    if (c >= 'a' && c <= 'z') o.push_back(c == 'a' ? std::string("ay") : std::string(1, c));
}

Words spell(const std::string& token, bool shouted) {
  Words o;
  std::string t = token;
  for (char& c : t) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  const char* coin = t[0] == '$' ? "dollar" : t[0] == kEuro ? "euro" : t[0] == kPound ? "pound" : nullptr;
  size_t a = coin || t[0] == '-' ? 1 : 0, b = a;
  while (b < t.size() && (digit(t[b]) || t[b] == '.' || t[b] == ',' || t[b] == ':')) ++b;
  if (b > a) {
    const std::string num = t.substr(a, b - a), tail = t.substr(b);
    if (coin) {
      const size_t p = num.find('.');
      const std::string whole = num.substr(0, p), cents = p != std::string::npos && num.size() == p + 3 ? num.substr(p + 1) : "";
      if (p != std::string::npos && cents.empty()) number(num, true, o), o.push_back(std::string(coin) + "s");
      else {
        cardinal(whole, o);
        o.push_back(whole == "1" ? coin : std::string(coin) + "s");
        if (!cents.empty() && cents != "00") number(cents[0] == '0' ? cents.substr(1) : cents, true, o);
      }
    } else if (tail == "st" || tail == "nd" || tail == "rd" || tail == "th") {
      ordinal(num, o);
      return o;
    } else if (tail == "s" && num.size() >= 2 && num.back() == '0') {  // "80s", "1990s"
      number(num, false, o);
      std::string& w = o.back();
      w = w.back() == 'y' ? w.substr(0, w.size() - 1) + "ies" : w + "s";
      return o;
    } else {
      number((a ? "-" : "") + num, !tail.empty(), o);
    }
    if (tail == "k" || tail == "m") o.push_back(tail == "k" ? "thousand" : "million");
    else if (!tail.empty()) {
      const Words more = spell(tail, false);
      o.insert(o.end(), more.begin(), more.end());
    }
    return o;
  }
  if (const auto it = shortForms().find(t); it != shortForms().end()) return split(it->second, o), o;
  if (t.find('.') != std::string::npos) {  // "u.s", "a.m"
    letterNames(t, o);
    return o;
  }
  bool hasVowel = false, letters = !t.empty();
  for (char c : t) hasVowel = hasVowel || vowel(c), letters = letters && c >= 'a' && c <= 'z';
  std::vector<Sound> s;
  if (letters && t.size() > 1 && !englishWord(t) && ((shouted && t.size() <= 5) || (!hasVowel && t.size() <= 5))) {
    letterNames(t, o);
    return o;
  }
  if (letters || t.find('\'') != std::string::npos) o.push_back(t);
  return o;
}

// ---- spelling rules ------------------------------------------------------------------------------------------------
// The first rule that fits the letters at a place wins; a letter's rules run from the special to the usual. In the places
// before and after: V a vowel letter, C a consonant letter, F one of e i y, * any number of consonants (none too), < the word's
// start, > its end, ~ "a vowel letter somewhere on that side". A capital-free sound list; '!' in front of a vowel: never the weak one.
struct Rule {
  const char* before;
  const char* letters;
  const char* after;
  const char* sounds;
};
const Rule kRules[] = {
    // a
    {"<", "a", ">", "AH"}, {"", "augh", "", "AO"}, {"", "aigh", "", "EY"}, {"pt", "ain", ">", "AH N"}, {"nt", "ain", ">", "AH N"}, {"rt", "ain", ">", "AH N"}, {"", "air", "", "EH R"}, {"", "ai", "", "!EY"},
    {"", "aye", ">", "EY"}, {"", "ay", "", "!EY"}, {"", "au", "", "!AO"}, {"", "aw", "V", "AH W"}, {"", "aw", "", "!AO"}, {"", "ae", "", "IY"}, {"", "aa", "", "!AA"}, {"", "ah", ">", "AA"},
    {"~*", "age", ">", "IH JH"}, {"~*", "ages", ">", "IH JH AH Z"}, {"", "arr", "V", "!EH R"}, {"", "are", ">", "EH R"}, {"", "ar", "V", "!EH R"}, {"w", "ar", "", "!AO R"},
    {"qu", "ar", "", "!AO R"}, {"~C", "ard", ">", "ER D"}, {"~l", "ar", ">", "ER"}, {"~C", "ar", ">", "ER"}, {"", "ar", "", "!AA R"},
    {"", "alk", ">", "AO K"}, {"", "all", ">", "AO L"}, {"", "alm", "", "AA M"}, {"", "alt", "", "!AO L T"}, {"", "ald", "", "!AO L D"}, {"<", "al", "C", "!AO L"},
    {"~*", "al", ">", "AH L"}, {"~*", "ally", ">", "AH L IY"}, {"~*", "able", ">", "AH B AH L"}, {"~*", "ary", ">", "!EH R IY"}, {"", "a", "ble", "!EY"}, {"", "ange", "", "!EY N JH"}, {"", "a", "ste>", "!EY"},
    {"", "a", "tion", "!EY"}, {"", "a", "tia", "!EY"}, {"", "a", "tie", "!EY"}, {"", "a", "cio", "!EY"}, {"", "a", "sion", "!EY"},
    {"~*", "ace", ">", "AH S"}, {"", "a", "Ce>", "!EY"}, {"", "a", "Cle>", "!EY"}, {"", "a", "cre>", "!EY"},
    {"w", "a", "g", "!AE"}, {"w", "a", "x", "!AE"}, {"w", "a", "ng", "!AE"}, {"w", "a", "Cer>", "!EY"}, {"w", "a", "Cy>", "!EY"}, {"w", "a", "k", "!EY"},
    {"w", "a", "C", "!AA"}, {"wh", "a", "t", "!AA"}, {"qu", "a", "C", "!AA"},
    {"*", "a", "Cer>", "!EY"}, {"<*", "a", "Cor>", "!EY"}, {"<*", "a", "Con>", "!EY"}, {"<*", "a", "Cy>", "!EY"}, {"<*", "a", "Cen>", "!EY"}, {"<*", "a", "Cent", "!EY"},
    {"<*", "a", "Co>", "!EY"}, {"<*", "a", "Cal>", "!EY"}, {"<*", "a", "Cis>", "!EY"}, {"<*", "a", "Cious", "!EY"}, {"<*", "a", "Cel>", "!EY"}, {"<*", "a", "ture", "!EY"},
    {"~*", "an", ">", "AH N"}, {"~*", "ant", ">", "AH N T"}, {"~*", "ance", ">", "AH N S"}, {"~*", "as", ">", "AH S"}, {"", "a", ">", "AH"}, {"", "a", "", "AE"},
    // b
    {"", "b", "t>", ""}, {"m", "b", ">", ""}, {"m", "b", "s>", ""}, {"m", "b", "er>", "B"}, {"", "bb", "", "B"}, {"", "b", "", "B"},
    // c
    {"", "cqu", "", "K W"}, {"<", "ch", "C", "K"}, {"s", "ch", "", "K"}, {"", "ch", "em", "K"}, {"", "ch", "o>", "K"}, {"", "ch", "aos", "K"}, {"", "ch", "ar", "CH"}, {"", "ch", "", "CH"},
    {"", "ck", "", "K"}, {"", "cc", "F", "K S"}, {"", "cc", "", "K"}, {"", "cian", "", "SH AH N"}, {"", "cial", "", "SH AH L"}, {"", "cious", "", "SH AH S"}, {"", "ceous", "", "SH AH S"},
    {"", "cient", "", "SH AH N T"}, {"", "c", "F", "S"}, {"", "c", "", "K"},
    // d
    {"", "dg", "e", "JH"}, {"", "dg", "i", "JH"}, {"", "dd", "", "D"}, {"", "d", "", "D"},
    // e
    {"", "eigh", "", "EY"}, {"", "eau", "", "!OW"}, {"", "eer", "", "IH R"}, {"", "ee", "", "!IY"}, {"", "ear", "C", "ER"}, {"", "ear", "", "IH R"}, {"", "ea", "d>", "EH"}, {"", "ea", "dy>", "EH"},
    {"", "ea", "th", "EH"}, {"", "ea", "sure", "EH"}, {"", "ea", "lth", "EH"}, {"", "ea", "nt>", "EH"}, {"", "ea", "ven", "EH"}, {"cr", "ea", "t", "IY EY"}, {"", "ea", "", "!IY"},
    {"c", "ei", "", "IY"}, {"", "ein", ">", "IY N"}, {"", "ei", "", "!IY"}, {"~*", "ey", ">", "IY"}, {"", "ey", "", "EY"},
    {"", "eu", "", "Y UW"}, {"<*r", "ew", "", "UW"}, {"<*l", "ew", "", "UW"}, {"<j", "ew", "", "UW"}, {"ch", "ew", "", "UW"}, {"n", "ew", "", "UW"}, {"", "ew", "", "Y UW"},
    {"", "ere", ">", "IH R"}, {"", "err", "V", "EH R"}, {"", "eri", "V", "IH R IY"}, {"<*", "er", "o>", "IH R"}, {"", "er", "V", "EH R"}, {"", "er", "", "ER"},
    {"~", "e", ">", ""}, {"", "e", ">", "IY"}, {"~", "e", "s>", ""}, {"~d", "ed", ">", "AH D"}, {"~t", "ed", ">", "AH D"}, {"", "e", "ment", ""}, {"", "e", "ly>", ""}, {"", "e", "ful", ""}, {"", "e", "less", ""},
    {"", "eo", "", "IY AA"}, {"", "e", "a>", "IY"}, {"", "ei", "", "IY"}, {"<b", "e", "CV", "IH"}, {"<r", "e", "CV", "IH"}, {"<d", "e", "CV", "IH"}, {"<pr", "e", "CV", "IH"}, {"<", "e", "le", "IH"}, {"<", "e", "ve", "IY"},
    {"", "ex", ">", "EH K S"}, {"<", "ex", "V", "IH G Z"}, {"<", "ex", "", "IH K S"}, {"", "e", "Ce>", "!IY"},
    {"~C*", "ent", ">", "AH N T"}, {"~C*", "ence", ">", "AH N S"}, {"~*", "en", ">", "AH N"}, {"~*", "el", ">", "AH L"}, {"~*", "et", ">", "AH T"}, {"", "e", "", "EH"},
    // f
    {"", "ff", "", "F"}, {"", "f", "", "F"},
    // g
    {"<", "gh", "", "G"}, {"", "gh", "", ""}, {"<", "gn", "", "N"}, {"", "gn", ">", "N"}, {"", "gg", "", "G"}, {"<", "gu", "F", "G"}, {"<", "gu", "a", "G"}, {"", "gue", ">", "G"},
    {"n", "g", "er>", "G"}, {"<", "g", "et", "G"}, {"<", "g", "ea", "G"}, {"<", "g", "ee", "G"}, {"<", "g", "ir", "G"}, {"<", "g", "if", "G"}, {"<", "g", "ig", "G"}, {"<", "g", "iv", "G"}, {"", "g", "le", "G"},
    {"", "g", "F", "JH"}, {"", "g", "", "G"},
    // h
    {"V", "h", ">", ""}, {"V", "h", "C", ""}, {"", "h", "", "HH"},
    // i
    {"", "igh", "", "AY"}, {"", "ign", ">", "AY N"}, {"", "ign", "s>", "AY N"}, {"", "ild", ">", "AY L D"}, {"", "ind", ">", "AY N D"}, {"", "iew", "", "Y UW"}, {"", "ique", ">", "IY K"},
    {"", "ire", "", "AY ER"}, {"", "irr", "V", "IH R"}, {"", "ir", "V", "IH R"}, {"", "ir", "", "ER"},
    {"<*", "ie", ">", "AY"}, {"<*", "ie", "d>", "AY"}, {"<*", "ie", "s>", "AY"}, {"", "ie", "nce", "AY AH"}, {"~*", "ie", "s>", "IY"}, {"~*", "ie", "d>", "IY"}, {"<*", "ie", "t", "AY AH"}, {"", "ie", "", "IY"},
    {"g", "io", "", "AH"}, {"ll", "io", "n", "Y AH"}, {"n", "io", "n", "Y AH"}, {"<*", "i", "V", "AY"}, {"", "ia", ">", "IY AH"}, {"", "ia", "", "IY AH"}, {"", "io", ">", "IY OW"}, {"", "iou", "s", "IY AH"}, {"", "io", "", "IY AH"}, {"", "iu", "", "IY AH"},
    {"~*", "ice", ">", "IH S"}, {"~*", "ive", ">", "IH V"}, {"~*", "ism", ">", "IH Z AH M"}, {"", "ism", ">", "IH Z AH M"}, {"~*", "ish", ">", "IH SH"}, {"~*", "ic", ">", "IH K"},
    {"", "i", "Ce>", "!AY"}, {"", "i", "Cle>", "!AY"}, {"<*", "i", "Cer>", "!AY"}, {"<*", "i", "Cal>", "!AY"}, {"<*", "i", "Cot>", "!AY"}, {"<*", "i", "Cen", "!AY"}, {"<*", "i", "Cus>", "!AY"}, {"<*", "i", "Co>", "!AY"}, {"<*", "i", "Cy>", "!AY"},
    {"", "i", ">", "IY"}, {"", "i", "", "IH"},
    // j
    {"", "j", "", "JH"},
    // k
    {"<", "kn", "", "N"}, {"", "kk", "", "K"}, {"", "k", "", "K"},
    // l
    {"C", "le", ">", "AH L"}, {"C", "les", ">", "AH L Z"}, {"", "ll", "", "L"}, {"", "l", "", "L"},
    // m
    {"", "mn", ">", "M"}, {"", "mm", "", "M"}, {"", "m", "", "M"},
    // n
    {"", "ng", ">", "NG"}, {"", "ngs", ">", "NG Z"}, {"", "n", "g*le", "NG"}, {"", "n", "gr", "NG"}, {"", "n", "go", "NG"}, {"", "n", "ger>", "NG"}, {"", "n", "gu", "NG"}, {"", "n", "ga", "NG"}, {"", "ng", "th", "NG K"}, {"", "ng", "C", "NG"},
    {"", "n", "k", "NG"}, {"", "n", "x", "NG"}, {"", "n", "ct", "NG"}, {"", "nn", "", "N"}, {"", "n", "", "N"},
    // o
    {"", "ought", "", "AO T"}, {"", "ough", ">", "AH F"}, {"", "ould", "", "UH D"}, {"~*", "our", ">", "ER"}, {"", "our", "", "AO R"}, {"", "ou", "p", "UW"}, {"", "ou", "ble", "AH"}, {"", "ou", "ple", "AH"}, {"", "ou", "ch>", "AH"}, {"", "oul", "d", "OW L"}, {"~*", "ous", ">", "AH S"}, {"", "ou", "", "!AW"},
    {"", "oar", "", "AO R"}, {"", "oa", "", "!OW"}, {"", "oor", "", "AO R"}, {"", "oo", "k", "UH"}, {"", "oo", "", "!UW"}, {"", "oi", "", "!OY"}, {"", "oy", "", "!OY"}, {"", "oe", ">", "OW"}, {"", "oe", "s>", "OW"},
    {"C", "ow", "n>", "AW"}, {"", "ow", "d", "AW"}, {"", "ow", "l", "AW"}, {"", "ower", "", "AW ER"}, {"", "ow", "el", "AW"}, {"", "ow", "", "!OW"},
    {"w", "or", "", "ER"}, {"~*", "or", ">", "ER"}, {"~*", "ory", ">", "ER IY"}, {"", "ore", ">", "AO R"}, {"", "orr", "", "AO R"}, {"", "or", "", "!AO R"},
    {"", "old", "", "!OW L D"}, {"", "olk", "", "OW K"}, {"", "olt", "", "!OW L T"}, {"<*", "oll", ">", "OW L"}, {"<*", "ost", ">", "OW S T"}, {"", "oss", "", "!AO S"}, {"", "ong", "", "!AO NG"}, {"", "off", "", "!AO F"}, {"", "oth", ">", "AO TH"}, {"", "og", ">", "AO G"},
    {"", "o", "Ce>", "!OW"}, {"", "o", "Cle>", "!OW"}, {"<*", "o", "Cen>", "!OW"}, {"", "o", "ker>", "!OW"}, {"<*", "o", "Cer>", "!OW"}, {"<*", "o", "Cy>", "!OW"}, {"<*", "o", "Cus", "!OW"}, {"<*", "o", "Cal>", "!OW"}, {"<*", "o", "Cent", "!OW"}, {"<*", "o", "Cor>", "!OW"}, {"", "o", "tion", "!OW"}, {"", "o", "tive", "!OW"}, {"", "o", "cean", "!OW"}, {"<*", "o", "Co>", "!OW"}, {"<*", "o", "Ca>", "!OW"},
    {"~*", "on", ">", "AH N"}, {"~*", "om", ">", "AH M"}, {"~*", "ons", ">", "AH N Z"}, {"~*", "ot", ">", "AH T"}, {"~*", "op", ">", "AH P"}, {"", "o", "V", "!OW"}, {"", "o", ">", "!OW"}, {"", "o", "", "AA"},
    // p
    {"", "ph", "", "F"}, {"<", "ps", "", "S"}, {"<", "pn", "", "N"}, {"", "pp", "", "P"}, {"", "p", "", "P"},
    // q
    {"", "que", ">", "K"}, {"", "qu", "", "K W"}, {"", "q", "", "K"},
    // r
    {"", "rh", "", "R"}, {"", "rr", "", "R"}, {"", "r", "", "R"},
    // s
    {"", "sch", "", "S K"}, {"", "sh", "", "SH"}, {"", "ssion", "", "SH AH N"}, {"", "ssure", "", "SH ER"}, {"s", "sion", "", "SH AH N"}, {"V", "sion", "", "ZH AH N"}, {"", "sion", "", "SH AH N"}, {"V", "sure", "", "ZH ER"}, {"", "stle", ">", "S AH L"}, {"", "sten", ">", "S AH N"}, {"", "stion", "", "S CH AH N"},
    {"", "sc", "F", "S"}, {"", "ss", "", "S"}, {"ou", "s", "e>", "S"}, {"oo", "s", "e>", "S"}, {"a", "s", "e>", "S"}, {"V", "s", "V", "Z"}, {"", "sm", ">", "Z AH M"}, {"", "s", "", "S"},
    // t
    {"", "tch", "", "CH"}, {"V", "th", "er", "DH"}, {"<", "th", "ere", "DH"}, {"", "th", "e>", "DH"}, {"", "th", "", "TH"}, {"", "tion", "", "SH AH N"}, {"", "tial", "", "SH AH L"}, {"", "tious", "", "SH AH S"}, {"", "tient", "", "SH AH N T"}, {"", "tience", "", "SH AH N S"}, {"", "ture", "", "CH ER"}, {"", "tu", "al", "CH UW"}, {"", "tu", "V", "CH UW"}, {"", "tt", "", "T"}, {"", "t", "", "T"},
    // u
    {"", "urr", "", "ER"}, {"", "ure", ">", "Y UH R"}, {"", "ur", "V", "Y UH R"}, {"", "ur", "", "ER"}, {"", "ui", "ld", "IH"}, {"", "ui", "", "UW"}, {"", "uy", "", "AY"}, {"", "ue", ">", "!UW"}, {"", "ull", ">", "UH L"}, {"~*", "um", ">", "AH M"}, {"~*", "us", ">", "AH S"}, {"~*", "ul", ">", "AH L"},
    {"<", "un", "", "!AH N"}, {"<", "u", "CV", "Y UW"}, {"", "ua", "", "UW AH"}, {"", "u", "V", "UW"},
    {"c", "u", "CV", "Y UW"}, {"b", "u", "CV", "Y UW"}, {"m", "u", "CV", "Y UW"}, {"p", "u", "CV", "Y UW"}, {"f", "u", "CV", "Y UW"}, {"h", "u", "CV", "Y UW"}, {"g", "u", "CV", "Y UW"}, {"", "u", "CV", "!UW"}, {"", "u", "Cle>", "!UW"}, {"", "u", ">", "!UW"}, {"", "u", "", "AH"},
    // v
    {"", "v", "", "V"},
    // w
    {"<", "wr", "", "R"}, {"<", "who", "", "HH UW"}, {"", "wh", "", "W"}, {"", "w", "", "W"},
    // x
    {"<", "x", "", "Z"}, {"", "x", "", "K S"},
    // y
    {"<", "y", "", "Y"}, {"<*", "y", ">", "AY"}, {"pl", "y", ">", "AY"}, {"f", "y", ">", "AY"}, {"", "y", ">", "IY"}, {"", "y", "Ce>", "AY"}, {"<*", "y", "CV", "AY"}, {"V", "y", "V", "Y"}, {"", "y", "", "IH"},
    // z
    {"", "zz", "", "Z"}, {"", "z", "", "Z"},
    {"", "'", "", ""},
};

// Does what stands before place `i` (read from right to left) or from place `i` on fit?
bool fitsAfter(const std::string& w, size_t i, const char* p) {
  for (; *p; ++p) {
    const char c = i < w.size() ? w[i] : '\0';
    if (*p == '>') return !c;
    if (*p == '*') {
      while (i < w.size() && consonant(w[i])) ++i;
      continue;
    }
    if (*p == 'V' ? !vowel(c) : *p == 'C' ? !consonant(c) : *p == 'F' ? !(c == 'e' || c == 'i' || c == 'y') : c != *p) return false;
    ++i;
  }
  return true;
}
bool fitsBefore(const std::string& w, size_t i, const char* p) {
  for (size_t k = std::strlen(p); k-- > 0;) {
    const char c = i > 0 ? w[i - 1] : '\0';
    if (p[k] == '<') return !c;
    if (p[k] == '~') {
      while (i > 0 && !vowel(w[i - 1])) --i;
      return i > 0;
    }
    if (p[k] == '*') {
      while (i > 0 && consonant(w[i - 1])) --i;
      continue;
    }
    if (p[k] == 'V' ? !vowel(c) : p[k] == 'C' ? !consonant(c) : c != p[k]) return false;
    --i;
  }
  return true;
}

struct Raw {
  Sound s;
  bool keeps = false;  // never the weak vowel
};
std::vector<Raw> byRules(const std::string& w) {
  std::vector<Raw> out;
  for (size_t i = 0; i < w.size();) {
    size_t step = 1;
    for (const Rule& r : kRules) {
      const size_t n = std::strlen(r.letters);
      if (w[i] != r.letters[0] || w.compare(i, n, r.letters) != 0 || !fitsBefore(w, i, r.before) || !fitsAfter(w, i + n, r.after)) continue;
      const char* p = r.sounds;
      while (*p) {
        Raw x;
        if (*p == '!') x.keeps = true, ++p;
        while (*p && *p != ' ') x.s.name += *p++;
        if (*p) ++p;
        out.push_back(x);
      }
      step = n;
      break;
    }
    i += step;
  }
  return out;
}

bool longVowel(const std::string& p) { return p == "EY" || p == "IY" || p == "AY" || p == "OW" || p == "UW" || p == "AW" || p == "OY" || p == "AO" || p == "ER"; }

// Which syllable of a word said by rules carries the stress.
size_t mainSyllable(const std::string& w, const std::vector<Raw>& s, const std::vector<size_t>& v) {
  const size_t n = v.size();
  if (n < 2) return 0;
  const auto back = [&](size_t k) { return n > k ? n - 1 - k : 0; };
  for (const char* e : {"tion", "sion", "cian", "tial", "cial", "tious", "cious", "ic", "ics", "tient", "cient"})
    if (ends(w, e)) return back(1);
  for (const char* e : {"ity", "ical", "ogy", "aphy", "etry", "ify", "ular", "ulate"})
    if (ends(w, e)) return back(2);
  for (const char* e : {"ia", "ial", "ian", "ium", "ious", "eous", "ior"})
    if (ends(w, e)) return back(2);
  if (ends(w, "ary") && n > 3) return back(3);
  for (const char* e : {"ee", "eer", "oon", "ique", "ette", "esque", "self"})
    if (ends(w, e)) return back(0);
  // a syllable is heavy with a long vowel, or with two consonants after a short one
  const auto heavy = [&](size_t k) {
    size_t after = 0;
    for (size_t i = v[k] + 1; i < s.size() && !isVowel(s[i].s.name); ++i) ++after;
    return longVowel(s[v[k]].s.name) || after >= 2;
  };
  bool light = false;  // a first syllable that is a prefix
  for (const char* p : {"be", "de", "re", "pre", "pro", "con", "com", "col", "cor", "ex", "en", "em", "in", "im", "dis", "sur", "sup", "sub", "per", "ob", "ac", "af", "al", "an", "ap", "ar", "as", "at", "ab", "ad", "ag", "un", "for", "mis"})
    if (w.size() > std::strlen(p) + 2 && w.compare(0, std::strlen(p), p) == 0) light = true;
  if (w[0] == 'a' && w.size() > 3 && consonant(w[1])) light = true;
  const std::string& last = s[v[n - 1]].s.name;
  if (n == 2) {
    const bool weakEnd = last == "AH" || last == "ER" || (v[1] + 1 == s.size() && (last == "IY" || last == "OW")) || last == "IH";
    return light && !weakEnd && heavy(1) ? 1 : 0;
  }
  if (light && n == 3 && (heavy(1) || last == "ER") && !longVowel(s[v[0]].s.name)) return 1;
  if ((ends(w, "ate") || ends(w, "ize") || ends(w, "ise") || ends(w, "ute"))) return back(2);
  if (heavy(n - 2) && s[v[n - 2]].s.name != "AH") return back(1);
  return back(2);
}

void rules(const std::string& w, std::vector<Sound>& out) {
  std::vector<Raw> s = byRules(w);
  std::vector<size_t> v;
  for (size_t i = 0; i < s.size(); ++i)
    if (isVowel(s[i].s.name)) v.push_back(i);
  if (!v.empty()) {
    const size_t m = mainSyllable(w, s, v);
    s[v[m]].s.stress = 1;
    for (size_t k = 0; k < v.size(); ++k) {
      if (k == m) continue;
      Raw& x = s[v[k]];
      const std::string& p = x.s.name;
      const bool lesser = (k + 2 == m || k == m + 2) && (x.keeps || k == 0) && p != "AH" && p != "ER" && !(v[k] + 1 == s.size());
      if (lesser) x.s.stress = 2;
      else if (!x.keeps && (p == "AE" || p == "AA" || (p == "EH" && !(v[k] + 1 < s.size() && s[v[k] + 1].s.name == "R")))) x.s.name = "AH";
    }
  }
  for (const Raw& r : s) out.push_back(r.s);
}

// ---- word parts ----------------------------------------------------------------------------------------------------

bool wordAsSounds(const std::string& w, std::vector<Sound>& out) {
  const char* s = englishWord(w);
  return s && readSounds(s, out);
}
bool parts(const std::string& w, std::vector<Sound>& out);
bool weak(const std::string& w);
// A stem, as spelled before an ending: the word list, then smaller parts; `spelledToo`: then the rules.
bool stem(const std::string& w, bool spelledToo, std::vector<Sound>& out) {
  if (w.size() < 2) return false;
  if (wordAsSounds(w, out) || parts(w, out)) return true;
  if (!spelledToo || std::none_of(w.begin(), w.end(), vowel)) return false;
  rules(w, out);
  return true;
}
void add(std::vector<Sound>& s, const char* more) {
  std::string all = more;
  for (size_t a = 0; a < all.size();) {
    size_t b = all.find(' ', a);
    if (b == std::string::npos) b = all.size();
    Sound x;
    x.name = all.substr(a, b - a);
    s.push_back(x);
    a = b + 1;
  }
}
// The stem of a word before an ending that starts with a vowel: "making" make, "running" run, "playing" play.
bool openStem(const std::string& t, std::vector<Sound>& out) {
  const size_t n = t.size();
  if (n < 2) return false;
  const bool twice = n > 3 && t[n - 1] == t[n - 2] && consonant(t[n - 1]);
  for (const std::string& c : {t, t + "e", twice ? t.substr(0, n - 1) : std::string()})
    if (!c.empty() && wordAsSounds(c, out)) return true;
  if (std::none_of(t.begin(), t.end(), vowel)) return false;
  if (twice && !std::strchr("lsfz", t[n - 1])) return stem(t.substr(0, n - 1), true, out);
  size_t groups = 0;
  for (size_t i = 0; i < n; ++i) groups += vowel(t[i]) && (i == 0 || !vowel(t[i - 1]));  // (vowel letters in a row: one)
  const bool one = consonant(t[n - 1]) && !std::strchr("wxy", t[n - 1]) && n > 1 && vowel(t[n - 2]) && (n < 3 || !vowel(t[n - 3]) || (n > 3 && t[n - 3] == 'u' && t[n - 4] == 'q'));
  const bool needs = (one && (groups == 1 || ends(t, "at") || ends(t, "iz") || ends(t, "id") || ends(t, "in"))) || std::strchr("cvuz", t[n - 1]) || ends(t, "dg") || ends(t, "ng") || ends(t, "rs") || ends(t, "ls") || ends(t, "as") || ends(t, "us") || (n > 2 && t[n - 1] == 'l' && consonant(t[n - 2]) && t[n - 2] != 'l' && t[n - 2] != 'r');
  return stem(needs && !(ends(t, "ng") && groups == 1 && t[n - 3] != 'a') ? t + "e" : t, true, out);
}

bool parts(const std::string& w, std::vector<Sound>& out) {
  const size_t n = w.size();
  std::vector<Sound> s;
  const auto done = [&] {
    out = s;
    return true;
  };
  if (const size_t q = w.find('\''); q != std::string::npos) {
    const std::string a = w.substr(0, q), b = w.substr(q + 1);
    if (b == "s" || b == "d" || b == "ll" || b == "ve" || b == "re" || b == "m") {
      if (!stem(a, true, s) && a.size() != 1) return false;
      if (s.empty() && !wordAsSounds(a, s)) return false;
      if (b == "s") {
        const std::string& e = s.back().name;
        add(s, e == "S" || e == "Z" || e == "SH" || e == "ZH" || e == "CH" || e == "JH" ? "AH Z" : e == "P" || e == "T" || e == "K" || e == "F" || e == "TH" ? "S" : "Z");
      } else {
        const bool open = isVowel(s.back().name);
        add(s, b == "d" ? (s.back().name == "D" || s.back().name == "T" ? "AH D" : "D") : b == "ll" ? (open ? "L" : "AH L") : b == "ve" ? (open ? "V" : "AH V") : b == "re" ? "ER" : "M");
      }
      return done();
    }
    return false;
  }
  if (n < 4) {
    if (n == 3 && w[2] == 's' && w[1] != 's' && w[1] != 'u' && w[1] != 'i' && wordAsSounds(w.substr(0, 2), s)) return add(s, "Z"), done();
    return false;
  }
  // -s, -es, -ies
  if (w[n - 1] == 's' && !std::strchr("sui", w[n - 2])) {
    bool got = false;
    if (ends(w, "ies") && n > 4) got = stem(w.substr(0, n - 3) + "y", true, s);
    else if (ends(w, "es") && (ends(w, "ches") || ends(w, "shes") || ends(w, "sses") || ends(w, "xes") || ends(w, "zzes") || ends(w, "oes"))) got = stem(w.substr(0, n - 2), true, s);
    else if (wordAsSounds(w.substr(0, n - 1), s)) got = true;
    else got = stem(w.substr(0, n - 1), true, s);
    if (got && !s.empty()) {
      const std::string& e = s.back().name;
      add(s, e == "S" || e == "Z" || e == "SH" || e == "ZH" || e == "CH" || e == "JH" ? "AH Z" : e == "P" || e == "T" || e == "K" || e == "F" || e == "TH" ? "S" : "Z");
      return done();
    }
  }
  // -ed
  if (ends(w, "ed") && !ends(w, "eed") && std::any_of(w.begin(), w.end() - 2, vowel)) {
    const bool got = ends(w, "ied") ? stem(w.substr(0, n - 3) + "y", true, s) : openStem(w.substr(0, n - 2), s);
    if (got && !s.empty()) {
      const std::string& e = s.back().name;
      add(s, e == "T" || e == "D" ? "AH D" : e == "P" || e == "K" || e == "F" || e == "TH" || e == "S" || e == "SH" || e == "CH" ? "T" : "D");
      return done();
    }
  }
  if (ends(w, "ing") && n > 4 && std::any_of(w.begin(), w.end() - 3, vowel) && openStem(w.substr(0, n - 3), s)) return add(s, "IH NG"), done();
  // endings that leave the stem as it is
  struct End {
    const char* letters;
    const char* sounds;
    bool spelledToo;
  };
  static const End list[] = {{"ness", "N AH S", true}, {"less", "L AH S", true}, {"ful", "F AH L", true}, {"fully", "F AH L IY", true}, {"ment", "M AH N T", true}, {"ments", "M AH N T S", true}, {"ship", "SH IH P", true},
                             {"hood", "HH UH D", true}, {"ward", "W ER D", false}, {"wards", "W ER D Z", false}, {"some", "S AH M", false}, {"man", "M AH N", false}, {"men", "M AH N", false}, {"dom", "D AH M", false}, {"teen", "T IY N", false}};
  for (const End& e : list)
    if (ends(w, e.letters) && n > std::strlen(e.letters) + 2) {
      const std::string t = w.substr(0, n - std::strlen(e.letters));
      if (t.back() == 'i' ? stem(t.substr(0, t.size() - 1) + "y", e.spelledToo, s) : stem(t, e.spelledToo, s)) return add(s, e.sounds), done();
    }
  if (ends(w, "ly") && n > 4) {
    const std::string t = w.substr(0, n - 2);
    if (ends(t, "i") ? stem(t.substr(0, t.size() - 1) + "y", true, s) : wordAsSounds(t, s) || (consonant(t[t.size() - 2]) && t.back() == 'b' && wordAsSounds(t + "le", s)) || (t.back() != 'l' && stem(t, true, s))) {
      if (s.back().name == "L") s.pop_back();
      return add(s, "L IY"), done();
    }
  }
  for (const char* e : {"er", "ers", "est", "or", "y", "able", "ist", "ists", "en"}) {  // only on a word we know
    const size_t k = std::strlen(e);
    if (!ends(w, e) || n < k + 3) continue;
    const std::string t = w.substr(0, n - k);
    const bool twice = t.size() > 3 && t[t.size() - 1] == t[t.size() - 2] && consonant(t.back());
    if (weak(t)) continue;  // ("they" is not "the" and an ending)
    if (wordAsSounds(t, s) || wordAsSounds(t + "e", s) || (twice && wordAsSounds(t.substr(0, t.size() - 1), s)) || (t.back() == 'i' && wordAsSounds(t.substr(0, t.size() - 1) + "y", s))) {
      const std::string x = e;
      return add(s, x == "er" || x == "or" ? "ER" : x == "ers" ? "ER Z" : x == "est" ? "AH S T" : x == "y" ? "IY" : x == "able" ? "AH B AH L" : x == "ist" ? "IH S T" : x == "ists" ? "IH S T S" : "AH N"), done();
    }
  }
  // two known words as one: the first is said stronger
  for (size_t k = n - 3; k >= 3; --k) {
    std::vector<Sound> a, b;
    if ((k == 3 && weak(w.substr(0, k))) || (n - k == 3 && weak(w.substr(k))) || !wordAsSounds(w.substr(0, k), a) || !wordAsSounds(w.substr(k), b)) continue;  // (no "can" in "candid")
    for (Sound& x : b) x.stress = x.stress == 1 ? 2 : 0;
    a.insert(a.end(), b.begin(), b.end());
    s = a;
    return done();
  }
  static const struct { const char* letters; const char* sounds; } fronts[] = {{"un", "AH N"}, {"re", "R IY"}, {"non", "N AA N"}, {"mis", "M IH S"}, {"dis", "D IH S"}, {"pre", "P R IY"}, {"over", "OW V ER"}, {"under", "AH N D ER"}, {"out", "AW T"}};
  for (const auto& f : fronts) {
    const size_t k = std::strlen(f.letters);
    std::vector<Sound> b;
    if (n < k + 3 || w.compare(0, k, f.letters) != 0 || !(wordAsSounds(w.substr(k), b) || (n > k + 5 && parts(w.substr(k), b)))) continue;
    add(s, f.sounds);
    for (Sound& x : s)
      if (isVowel(x.name)) {
        x.stress = 2;
        break;
      }
    s.insert(s.end(), b.begin(), b.end());
    return done();
  }
  return false;
}

// ---- words together ------------------------------------------------------------------------------------------------

bool weak(const std::string& w) {
  static const std::set<std::string> s = {"a", "an", "the", "and", "or", "but", "of", "to", "in", "on", "at", "by", "for", "from", "with", "as", "than", "if", "is", "are", "am", "was", "were", "be", "been",
                                          "has", "have", "had", "do", "does", "can", "could", "will", "would", "shall", "should", "must", "i", "you", "he", "she", "it", "we", "they", "me", "him", "her", "us",
                                          "them", "my", "your", "his", "its", "our", "their", "that", "so", "into", "some", "there", "i'm", "it's", "you're", "we're", "they're", "i'll", "i've", "i'd"};
  return s.count(w) != 0;
}
void link(std::vector<Said>& w) {
  for (size_t i = 0; i < w.size(); ++i) {
    if (w[i].words.size() != 1 || w[i].marked) continue;
    const std::string& t = w[i].words[0];
    const bool last = i + 1 == w.size() || w[i].after != After::Nothing;
    const bool beforeVowel = !last && !w[i + 1].sounds.empty() && isVowel(w[i + 1].sounds[0].name);
    const auto as = [&](const char* s) {
      readSounds(s, w[i].sounds);
      syllabify(w[i].sounds, english());
    };
    if (last) {
      w[i].weak = false;  // the last word of a phrase is said in full
      continue;
    }
    if (t == "the") as(beforeVowel ? "DH IY" : "DH AH");
    else if (t == "to" && !beforeVowel) as("T AH");
    else if (t == "and" && i > 0) as("AH N D");
    else if (t == "for" && i > 0) as("F ER");
    else if (t == "can" && i > 0) as("K AH N");
    else if (t == "at" && i > 0) as("AH T");
    else if (t == "a") as(beforeVowel ? "EY" : "AH");
    else if ((t == "has" || t == "have" || t == "had") && i > 0 && !w[i - 1].weak) w[i].weak = false;
    if (w[i].weak)
      for (Sound& s : w[i].sounds)
        if (s.stress == 1) s.stress = 2;
  }
}

bool onset(const std::string& a, const std::string& b) {
  static const std::set<std::string> s = {"P L", "P R", "B L", "B R", "T R", "D R", "K L", "K R", "G L", "G R", "F L", "F R", "TH R", "SH R", "S P", "S T", "S K", "S M", "S N", "S L", "S W", "T W", "D W", "K W", "G W",
                                          "P Y", "B Y", "K Y", "F Y", "M Y", "HH Y", "V Y", "HH W", "S F"};
  return s.count(a + " " + b) != 0;
}

}  // namespace

const Language& english() {
  static const Language l = {"en", spell, wordAsSounds, rules, parts, weak, link, onset};
  return l;
}

}  // namespace gl::speech::front
