// Gridline - K-603: see SingWords.h.
#include "SingWords.h"
#include <algorithm>
#include <cctype>
#include <mutex>
#include <unordered_map>

namespace gl::singing {

namespace {

using speech::front::Sound;

bool ascii(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
}
bool letter(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }
// Not longer than a note's word may be (a longer one is not read back from a file), and cut between two characters.
void fit(std::string& t) {
  if (t.size() <= kMaxText) return;
  size_t n = kMaxText;
  while (n > 0 && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
  t.resize(n);
  while (!t.empty() && t.back() == ' ') t.pop_back();
}
char low(char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }

speech::front::Options options(const OwnWord* w) {
  speech::front::Options o;
  if (w && !w->sounds.empty()) o.userWords[w->word] = w->sounds;
  return o;
}

// A word's sounds do not depend on its neighbours here, so they are kept: a program build asks for every word of the song.
std::vector<Sound> soundsOf(const std::string& word, const OwnWords& own) {
  const OwnWord* o = findOwn(own, plainWord(word));
  const std::string key = word + '\n' + (o ? o->sounds : std::string());
  static std::mutex m;
  static std::unordered_map<std::string, std::vector<Sound>> known;
  {
    const std::lock_guard<std::mutex> lock(m);
    if (const auto it = known.find(key); it != known.end()) return it->second;
  }
  std::vector<Sound> s;
  for (const auto& w : speech::front::analyse(word, options(o)).words) s.insert(s.end(), w.sounds.begin(), w.sounds.end());
  const std::lock_guard<std::mutex> lock(m);
  if (known.size() >= 20000) known.clear();
  known.emplace(key, s);
  return s;
}
size_t vowels(const std::vector<Sound>& s) {
  return static_cast<size_t>(std::count_if(s.begin(), s.end(), [](const Sound& x) { return speech::front::isVowel(x.name); }));
}
// The consonants each syllable after the first starts with.
std::vector<size_t> onsets(const std::vector<Sound>& s) {
  std::vector<size_t> out;
  for (size_t i = 0; i < s.size(); ++i)
    if (s[i].syllable) {
      size_t n = 0;
      while (i + n < s.size() && !speech::front::isVowel(s[i + n].name)) ++n;
      out.push_back(n);
    }
  if (!out.empty()) out.erase(out.begin());
  return out;
}

struct Range {
  size_t from = 0, to = 0;
};

// Where the spelling of a word (letters and apostrophes, plain ASCII) is cut so that its parts are its syllables.
std::vector<std::string> bySyllable(const std::string& word, const OwnWords& own) {
  const std::vector<Sound> snd = soundsOf(word, own);
  const size_t want = vowels(snd);
  std::string w;
  for (char c : word) w += low(c);
  if (want < 2 || !ascii(word)) return {word};
  // The groups of vowel letters.
  std::vector<Range> g;
  const auto vowel = [&](size_t i) {
    const char c = w[i];
    if (c == 'u' && i && w[i - 1] == 'q') return false;
    if (i == 3 && w.size() > 4 && w.compare(0, 4, "some") == 0) return false;  // "some|one"
    const auto plain = [&](size_t k) { return k < w.size() && std::string("aeiou").find(w[k]) != std::string::npos; };
    if (c == 'y') return i > 0 && !(plain(i - 1) && plain(i + 1));  // "cry|ing", "play|ing"
    return plain(i);
  };
  for (size_t i = 0; i < w.size(); ++i)
    if (vowel(i)) {
      if (!g.empty() && g.back().to == i) ++g.back().to;
      else g.push_back({i, i + 1});
    }
  // Too many: silent letters. The "e" at the end first, then the one of -es and -ed, then one inside ("some|thing").
  const auto silent = [&](size_t k) {
    const Range& r = g[k];
    if (k == 0 || r.to - r.from != 1 || w[r.from] != 'e') return 0;
    if (r.to == w.size()) return 4;
    if (r.to + 1 == w.size() && (w[r.to] == 's' || w[r.to] == 'd')) return 3;
    return r.from >= 2 && !vowel(r.from - 1) ? 2 : 1;
  };
  // "ta|ble": the l is the vowel, and takes one letter before it along.
  const bool ble = w.size() > 3 && !g.empty() && g.back().to - g.back().from == 1 && w[g.back().from] == 'e' && g.back().from + 2 >= w.size() &&
                   w[g.back().from - 1] == 'l' && !vowel(g.back().from - 2) && g.back().from > 1 && snd.size() > 1;
  // An "e" at the end is silent, also where the word seems to need it ("sci|ence"), unless nothing else gives the syllable.
  Range end;
  if (!ble && g.size() > 1 && g.size() <= want && g.back().to == w.size() && g.back().to - g.back().from == 1 && w.back() == 'e') end = g.back(), g.pop_back();
  while (g.size() > want) {
    size_t at = 0;
    int best = 0;
    for (size_t k = 0; k < g.size(); ++k)
      if (const int q = silent(k); q > best) best = q, at = k;
    if (!best) break;
    g.erase(g.begin() + static_cast<std::ptrdiff_t>(at));
  }
  // Too few: two vowels side by side ("li|on").
  while (g.size() < want) {
    size_t at = g.size();
    for (const char* two : {"io", "ia", "iu", "eo", "ua", "uo", "ie", "ui", "ue", "ea", "oe", "yi", "ei", "oi"})
      for (size_t k = 0; k < g.size() && at == g.size(); ++k)
        if (g[k].to - g[k].from >= 2)
          if (const size_t p = w.substr(g[k].from, g[k].to - g[k].from).find(two); p != std::string::npos) {
            const size_t cut = g[k].from + p + 1;
            const Range r = {cut, g[k].to};
            g[k].to = cut;
            g.insert(g.begin() + static_cast<std::ptrdiff_t>(k) + 1, r);
            at = k;
            break;
          }
    if (at == g.size() || g.size() >= want) break;
  }
  if (g.size() < want && end.to && speech::front::isVowel(snd.back().name) && snd.back().name != "ER") g.push_back(end);  // "re|ci|pe", but "fire"
  if (g.size() < want && w.size() > 4 && w.compare(w.size() - 3, 3, "n't") == 0) return {word.substr(0, word.size() - 3), word.substr(word.size() - 3)};
  const std::vector<size_t> starts = onsets(snd);
  std::vector<std::string> out;
  size_t from = 0;
  for (size_t k = 0; k + 1 < g.size(); ++k) {
    // The letters between two vowels, from the right: as many as the next syllable has consonants to start with.
    size_t cut = g[k + 1].from;
    const size_t floor = g[k].to;
    size_t need = k < starts.size() && g.size() == want ? starts[k] : 1;
    if (ble && k + 2 == g.size()) --cut, need = 1;
    // "Yes|ter|day": written that way; sung, the S goes with the T.
    if (need == 2 && cut >= 2 && cut - 2 >= floor && w[cut - 2] == 's' && std::string("tpkc").find(w[cut - 1]) != std::string::npos && g[k].to - g[k].from == 1 && g[k].from > 0) need = 1;
    while (need > 0 && cut > floor) {
      const char c = w[cut - 1];
      if (!letter(c) || vowel(cut - 1) || c == 'e') break;  // an apostrophe or a silent "e" stays with what is before it
      size_t n = 1;
      if (cut - floor >= 2) {
        const std::string two = w.substr(cut - 2, 2);
        for (const char* d : {"ch", "sh", "th", "ph", "ck", "wh", "gh"})
          if (two == d) n = 2;
        if (two == "ck") break;  // "roc|ket" would lie: "rock|et"
      }
      cut -= n, --need;
    }
    if (cut <= from) continue;
    out.push_back(word.substr(from, cut - from));
    from = cut;
  }
  out.push_back(word.substr(from));
  return out;
}

// A word as typed, with signs around it: the signs stay with the first and the last part.
void addWord(std::vector<NoteWord>& out, const std::string& token, const OwnWords& own) {
  size_t a = 0, b = token.size();
  const auto part = [](char c) { return static_cast<unsigned char>(c) >= 0x80 || std::isalnum(static_cast<unsigned char>(c)); };
  while (a < b && !part(token[a])) ++a;
  while (b > a && !part(token[b - 1])) --b;
  if (a == b) {  // only signs: they belong to the word before
    if (!out.empty() && out.back().text != kHold) out.back().text += token, fit(out.back().text);
    return;
  }
  const std::string before = token.substr(0, a), word = token.substr(a, b - a), after = token.substr(b);
  std::vector<std::string> p;
  const auto cutAt = [&](const std::string& s, const std::string& pattern) {  // the pattern's cuts in this spelling
    std::vector<std::string> v;
    size_t from = 0, at = 0;
    for (char c : pattern)
      if (c == '-') v.push_back(s.substr(from, at - from)), from = at;
      else ++at;
    v.push_back(s.substr(from));
    v.erase(std::remove(v.begin(), v.end(), std::string()), v.end());
    return v;
  };
  if (word.find('-') != std::string::npos) {
    std::string plain;
    for (char c : word)
      if (c != '-') plain += c;
    p = cutAt(plain, word);
  } else if (const OwnWord* o = findOwn(own, plainWord(word)); o && !o->split.empty()) {
    p = cutAt(word, o->split);
  } else {
    p = bySyllable(word, own);
  }
  for (size_t i = 0; i < p.size(); ++i) {
    NoteWord n;
    n.text = (i == 0 ? before : "") + p[i] + (i + 1 == p.size() ? after : "");
    n.goesOn = i + 1 < p.size();
    fit(n.text);
    out.push_back(std::move(n));
  }
}

}  // namespace

std::string plainWord(const std::string& text) {
  size_t a = 0, b = text.size();
  const auto part = [](char c) { return static_cast<unsigned char>(c) >= 0x80 || std::isalnum(static_cast<unsigned char>(c)); };
  while (a < b && !part(text[a])) ++a;
  while (b > a && !part(text[b - 1])) --b;
  std::string s;
  for (size_t i = a; i < b; ++i)
    if (text[i] != '-') s += low(text[i]);
  return s;
}

const OwnWord* findOwn(const OwnWords& own, const std::string& word) {
  const auto it = std::find_if(own.begin(), own.end(), [&](const OwnWord& w) { return w.word == word; });
  return it == own.end() ? nullptr : &*it;
}

void remember(OwnWords& own, OwnWord w) {
  w.word = plainWord(w.word);
  if (w.word.empty()) return;
  const auto it = std::find_if(own.begin(), own.end(), [&](const OwnWord& x) { return x.word == w.word; });
  const bool nothing = w.split.empty() && w.sounds.empty();
  if (it != own.end() && nothing) own.erase(it);
  else if (it != own.end()) *it = std::move(w);
  else if (!nothing && own.size() < kMaxOwnWords) own.push_back(std::move(w));
}

std::vector<NoteWord> pieces(const std::string& line, const OwnWords& own) {
  std::vector<NoteWord> out;
  std::string token;
  const auto say = [&] {
    if (!token.empty() && std::all_of(token.begin(), token.end(), [](char c) { return c == '-'; })) {
      for (size_t i = 0; i < token.size(); ++i) {  // "low ---" holds over three notes
        NoteWord n;
        n.text = kHold;
        out.push_back(n);
      }
    } else if (!token.empty()) {
      addWord(out, token, own);
    }
    token.clear();
  };
  for (char c : line) {
    if (std::isspace(static_cast<unsigned char>(c))) say();
    else token += c;
  }
  say();
  // A hold after a part that goes on stands between two parts of one word ("ri - ver"): the word goes on after it.
  return out;
}

std::string lineOf(const std::vector<NoteWord>& words) {
  std::string s;
  bool joined = false;
  for (const NoteWord& w : words) {
    if (w.text.empty()) continue;
    if (!s.empty()) s += joined && w.text != kHold ? "-" : " ";
    s += w.text;
    joined = w.goesOn && w.text != kHold;
  }
  return s;
}

Spread spread(std::vector<Note>& notes, const std::vector<size_t>& which, const std::string& line, const OwnWords& own) {
  std::vector<size_t> order;
  for (size_t i : which)
    if (i < notes.size() && !notes[i].slide) order.push_back(i);
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return notes[a].start < notes[b].start; });
  const std::vector<NoteWord> p = pieces(line, own);
  Spread r;
  size_t k = 0;
  for (size_t i = 0; i < order.size() && k < p.size(); ++k) {
    const Tick at = notes[order[i]].start;
    for (; i < order.size() && notes[order[i]].start == at; ++i) notes[order[i]].word = p[k];
    ++r.notes;
  }
  r.left = p.size() - k;
  r.rest = lineOf({p.begin() + static_cast<std::ptrdiff_t>(k), p.end()});
  return r;
}

std::vector<Sung> pronounce(const std::vector<NoteWord>& words, const OwnWords& own) {
  std::vector<Sung> out(words.size());
  const auto put = [](Sung& s, const std::vector<Sound>& snd) {
    size_t a = 0, b = snd.size();
    while (a < b && !speech::front::isVowel(snd[a].name)) ++a;
    if (a == b) {  // "hmm", "sh": nothing to hold but the consonants themselves
      s.body = snd;
      return;
    }
    while (b > a && !speech::front::isVowel(snd[b - 1].name)) --b;
    s.onset.assign(snd.begin(), snd.begin() + static_cast<std::ptrdiff_t>(a));
    s.body.assign(snd.begin() + static_cast<std::ptrdiff_t>(a), snd.begin() + static_cast<std::ptrdiff_t>(b));
    s.coda.assign(snd.begin() + static_cast<std::ptrdiff_t>(b), snd.end());
  };
  bool any = false;
  for (size_t i = 0; i < words.size(); ++i) {
    const NoteWord& w = words[i];
    if (w.text.empty() && w.sounds.empty()) {
      out[i].holds = any;
      if (!any) {
        any = true;
        Sound ah;
        ah.name = "AA", ah.stress = 1, ah.syllable = true;
        out[i].body = {ah}, out[i].wordStart = true;
      }
      continue;
    }
    if (w.text == kHold) {
      out[i].holds = any;
      if (!any) out[i].body = {}, out[i].holds = true;
      continue;
    }
    any = true;
    // The word's other parts: up to one that does not go on (holds in between belong to it).
    std::vector<size_t> at = {i};
    std::string whole = plainWord(w.text);
    for (size_t j = i; words[at.back()].goesOn && ++j < words.size();) {
      if (words[j].text == kHold) continue;
      if (words[j].text.empty()) break;
      at.push_back(j), whole += plainWord(words[j].text);
    }
    std::vector<Sound> snd, typed;
    if (at.size() > 1 || w.sounds.empty() || !speech::front::readSounds(w.sounds, typed)) snd = soundsOf(whole, own);
    // One syllable each, the last note takes what is left.
    std::vector<size_t> starts;
    for (size_t k = 0; k < snd.size(); ++k)
      if (snd[k].syllable || k == 0) starts.push_back(k);
    for (size_t k = 0; k < at.size(); ++k) {
      Sung& s = out[at[k]];
      s.wordStart = k == 0;
      std::vector<Sound> own1;
      if (!words[at[k]].sounds.empty() && speech::front::readSounds(words[at[k]].sounds, own1)) {
        put(s, own1);
        continue;
      }
      if (k >= starts.size()) {  // more parts than syllables: the vowel goes on
        s.holds = true;
        continue;
      }
      const size_t a = starts[k], b = k + 1 < at.size() && k + 1 < starts.size() ? starts[k + 1] : snd.size();
      put(s, {snd.begin() + static_cast<std::ptrdiff_t>(a), snd.begin() + static_cast<std::ptrdiff_t>(b)});
    }
    i = at.back();
    for (size_t j = at.front(); j < i; ++j)
      if (words[j].text == kHold) out[j].holds = true;
  }
  return out;
}

std::string shown(const Sung& s) {
  std::string t;
  for (const auto* v : {&s.onset, &s.body, &s.coda})
    for (const Sound& x : *v) {
      if (!t.empty()) t += ' ';
      for (char c : x.name) t += low(c);
    }
  return t;
}

void setText(NoteWord& w, const std::string& text) {
  std::string t;
  bool gap = false;
  for (char c : text) {
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7f) {
      gap = !t.empty();
      continue;
    }
    if (gap) t += ' ', gap = false;
    t += c;
  }
  fit(t);
  if (t == w.text) return;
  w.text = std::move(t), w.sounds.clear();
  if (w.text.empty() || w.text == kHold) w.goesOn = false;
}

void afterCut(NoteWord& right) {
  if (right.text.empty() && right.sounds.empty()) return;
  right = {};
  right.text = kHold;
}

NoteWord glued(const NoteWord& a, const NoteWord& b) {
  if (b.text.empty() || b.text == kHold) return a;
  if (a.text.empty() || a.text == kHold) return b;
  NoteWord w = a;
  w.text = a.text + (a.goesOn ? "" : " ") + b.text;
  if (w.text.size() > kMaxText) return a;
  w.goesOn = b.goesOn;
  w.sounds = !a.sounds.empty() && !b.sounds.empty() ? a.sounds + " " + b.sounds : "";
  if (w.sounds.size() > kMaxText) w.sounds.clear();  // (as it would be read back from a file)
  return w;
}

}  // namespace gl::singing
