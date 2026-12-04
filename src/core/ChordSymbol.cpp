// Gridline — K-102: chord symbol parser and formatter (see ChordSymbol.h).
#include "ChordSymbol.h"
#include <algorithm>
#include <cctype>

namespace gl::harmony {

namespace {

bool blackKey(int pc) { return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10; }
int wrap12(int v) { return ((v % 12) + 12) % 12; }

// A cursor over the symbol's bytes (UTF-8 signs are matched as byte strings).
struct Cur {
  std::string_view s;
  size_t i = 0;
  bool end() const { return i >= s.size(); }
  char peek(size_t k = 0) const { return i + k < s.size() ? s[i + k] : '\0'; }
  bool at(std::string_view lit) const { return s.substr(i, lit.size()) == lit; }
  bool eat(std::string_view lit) {
    if (!at(lit)) return false;
    i += lit.size();
    return true;
  }
  bool digit(size_t k = 0) const { return std::isdigit(static_cast<unsigned char>(peek(k))) != 0; }
  // A number of up to two digits; -1 when none.
  int number() {
    if (!digit()) return -1;
    int v = 0, n = 0;
    while (digit() && n < 2) {
      v = v * 10 + (peek() - '0');
      ++i;
      ++n;
    }
    if (digit()) return -2;  // three digits: not a chord number
    return v;
  }
  void skipSpaces() {
    while (!end() && (peek() == ' ' || peek() == '\t')) ++i;
  }
};

constexpr std::string_view kSharpSign = "\xE2\x99\xAF";  // ♯
constexpr std::string_view kFlatSign = "\xE2\x99\xAD";   // ♭

bool eatFlat(Cur& c) { return c.eat("b") || c.eat(kFlatSign); }
bool eatSharp(Cur& c) { return c.eat("#") || c.eat(kSharpSign); }

// 1: "maj"/"M" (a major seventh once a number follows), 2: a triangle (major seventh even alone), 0: none.
int majorWord(Cur& c) {
  if (c.eat("maj") || c.eat("Maj") || c.eat("MAJ")) return 1;
  if (c.eat("\xCE\x94") || c.eat("\xE2\x96\xB3") || c.eat("^")) return 2;  // Δ △ ^
  if (c.at("ma") && c.digit(2)) {
    c.i += 2;
    return 1;
  }
  if (c.peek() == 'M' && !c.at("Maj") && !c.at("MAJ")) {
    ++c.i;
    return 1;
  }
  return 0;
}

const char* const kSharpNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* const kFlatNames[12] = {"C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B"};

struct AlterName {
  uint16_t bit;
  const char* text;
};
const AlterName kAlterNames[] = {{kFlat5, "b5"}, {kSharp5, "#5"}, {kFlat9, "b9"}, {kSharp9, "#9"}, {kSharp11, "#11"}, {kFlat13, "b13"}};
const AlterName kAddNames[] = {{kAdd2, "add2"}, {kAdd4, "add4"}, {kAdd9, "add9"}, {kAdd11, "add11"}, {kAdd13, "add13"}};

// An alteration from an accidental and a number; 0 = not one.
uint16_t alterOf(bool sharp, int n) {
  if (sharp) return n == 5 ? kSharp5 : n == 9 ? kSharp9 : n == 11 ? kSharp11 : 0;
  return n == 5 ? kFlat5 : n == 9 ? kFlat9 : n == 13 ? kFlat13 : 0;
}

// Parses the quality and modifiers (everything after the root, up to a slash bass).
bool parseQuality(Cur& c, ChordSpell& s) {
  int maj = 0;
  bool halfDim = false, dim = false;
  // ---- the quality word ----
  if (c.eat("\xC3\xB8") || c.eat("\xC3\x98")) {  // ø Ø
    s.triad = Triad::Diminished;
    halfDim = true;
  } else if (c.eat("dim") || c.eat("\xC2\xB0")) {  // dim °
    s.triad = Triad::Diminished;
    dim = true;
  } else if (c.peek() == 'o' && !c.at("omit")) {  // o
    ++c.i;
    s.triad = Triad::Diminished;
    dim = true;
  } else if (c.eat("aug")) {
    s.triad = Triad::Augmented;
  } else if (c.peek() == '+' && !(c.peek(1) == '5' || c.peek(1) == '9' || c.peek(1) == '1')) {  // "+" (but "+5", "+9", "+11": alterations)
    ++c.i;
    s.triad = Triad::Augmented;
  } else if (c.at("maj") || c.at("Maj") || c.at("MAJ") || (c.at("ma") && c.digit(2))) {
    maj = majorWord(c);
  } else if (c.eat("min") || c.eat("mi")) {
    s.triad = Triad::Minor;
  } else if (c.peek() == 'm' || c.peek() == '-') {
    ++c.i;
    s.triad = Triad::Minor;
  } else {
    maj = majorWord(c);
  }
  if (!maj && s.triad != Triad::Major) maj = majorWord(c);  // mMaj7, dimMaj7, augMaj7
  // ---- the number ----
  const size_t numAt = c.i;
  const int n = c.number();
  if (n == -2) return false;
  auto seventhKind = [&]() { return maj ? Seventh::Major7 : (dim && !halfDim) ? Seventh::Diminished : Seventh::Minor7; };
  if (n == 5) {
    if (s.triad != Triad::Major || maj) return false;
    s.triad = Triad::Power;
  } else if (n == 6 || n == 69) {
    s.seventh = Seventh::Sixth;
    if (n == 69 || c.eat("/9")) s.top = 9;
  } else if (n == 7 || n == 9 || n == 11 || n == 13) {
    s.seventh = seventhKind();
    if (n != 7) s.top = n;
  } else if (n >= 0) {
    c.i = numAt;
    return false;
  } else if (maj == 2 || halfDim) {
    s.seventh = halfDim ? Seventh::Minor7 : Seventh::Major7;
  }
  // ---- modifiers ----
  int depth = 0;  // brackets must pair up: "(b9,#11)"
  while (!c.end() && c.peek() != '/') {
    const char ch = c.peek();
    if (ch == '(' || ch == ')') {
      depth += ch == '(' ? 1 : -1;
      if (depth < 0 || depth > 1) return false;
      ++c.i;
      continue;
    }
    if (ch == ',' || ch == ' ' || ch == '\t') {
      ++c.i;
      continue;
    }
    if (c.eat("sus")) {
      if (s.triad != Triad::Major && s.triad != Triad::Sus2 && s.triad != Triad::Sus4) return false;
      if (c.eat("24") || c.eat("42")) {
        s.triad = Triad::Sus2;
        s.add |= kAdd4;
      } else if (c.eat("2")) {
        s.triad = Triad::Sus2;
      } else {
        (void)c.eat("4");
        s.triad = Triad::Sus4;
      }
      continue;
    }
    if (c.eat("add")) {
      bool sharp = false, flat = false;
      if (eatSharp(c) || c.eat("+")) sharp = true;
      else if (eatFlat(c) || c.eat("-")) flat = true;
      const int a = c.number();
      if (sharp || flat) {
        const uint16_t bit = alterOf(sharp, a);
        if (!bit) return false;
        s.alter |= bit;
      } else if (a == 2) {
        s.add |= kAdd2;
      } else if (a == 4) {
        s.add |= kAdd4;
      } else if (a == 6) {
        if (s.seventh != Seventh::None) return false;
        s.seventh = Seventh::Sixth;
      } else if (a == 9) {
        s.add |= kAdd9;
      } else if (a == 11) {
        s.add |= kAdd11;
      } else if (a == 13) {
        s.add |= kAdd13;
      } else {
        return false;
      }
      continue;
    }
    if (c.eat("omit") || c.eat("no")) {
      const int a = c.number();
      if (a == 3) s.omit |= kNo3;
      else if (a == 5) s.omit |= kNo5;
      else return false;
      continue;
    }
    if (c.eat("alt")) {
      s.alter |= kAltered;
      if (s.seventh == Seventh::None) s.seventh = Seventh::Minor7;
      continue;
    }
    if (s.seventh == Seventh::None && s.triad != Triad::Major && s.triad != Triad::Power) {  // m(maj7), dim(maj9)
      const size_t at = c.i;
      if (majorWord(c)) {
        const int a = c.number();
        if (a == 7 || a == 9 || a == 11 || a == 13 || (a < 0 && c.i > at)) {
          s.seventh = Seventh::Major7;
          if (a > 7) s.top = a;
          continue;
        }
        return false;
      }
    }
    bool sharp = false, flat = false;
    if (eatSharp(c) || c.eat("+")) sharp = true;
    else if (eatFlat(c) || c.eat("-")) flat = true;
    if (sharp || flat) {
      const uint16_t bit = alterOf(sharp, c.number());
      if (!bit) return false;
      s.alter |= bit;
      continue;
    }
    if (c.digit()) {  // "(9)", "(11)", "(13)": added notes; "(6)" a sixth
      const int a = c.number();
      if (a == 9) s.add |= kAdd9;
      else if (a == 11) s.add |= kAdd11;
      else if (a == 13) s.add |= kAdd13;
      else if (a == 6 && s.seventh == Seventh::None) s.seventh = Seventh::Sixth;
      else return false;
      continue;
    }
    return false;
  }
  return depth == 0;
}

}  // namespace

std::string noteName(int pitchClass, bool flat) {
  const int pc = wrap12(pitchClass);
  return flat ? kFlatNames[pc] : kSharpNames[pc];
}

size_t parseNote(std::string_view text, int& pitchClass, bool* flat) {
  if (text.empty()) return 0;
  static const int kBase[7] = {9, 11, 0, 2, 4, 5, 7};  // A..G
  const char l = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
  if (l < 'A' || l > 'G') return 0;
  Cur c{text, 1};
  int pc = kBase[l - 'A'];
  bool fl = false;
  for (int k = 0; k < 2; ++k) {
    if (eatSharp(c)) {
      ++pc;
    } else if (c.peek() == 'b' || c.at(kFlatSign)) {
      // "b" is a flat unless it starts an alteration written right after the root ("Cb9" is C flat 9 as
      // lead sheets read it; alterations after a root are written in brackets by format()).
      (void)eatFlat(c);
      --pc;
      fl = true;
    } else {
      break;
    }
  }
  pitchClass = wrap12(pc);
  if (flat) *flat = fl;
  return c.i;
}

ChordSpell normalized(ChordSpell s) {
  s.root = wrap12(s.root);
  if (s.bass >= 0) s.bass = wrap12(s.bass);
  if (s.bass == s.root) s.bass = -1;
  if (s.bass < -1) s.bass = -1;
  if (static_cast<unsigned>(s.triad) >= static_cast<unsigned>(Triad::Count)) s.triad = Triad::Major;
  if (static_cast<unsigned>(s.seventh) >= static_cast<unsigned>(Seventh::Count)) s.seventh = Seventh::None;
  s.alter &= kFlat5 | kSharp5 | kFlat9 | kSharp9 | kSharp11 | kFlat13;
  s.add &= kAdd2 | kAdd4 | kAdd9 | kAdd11 | kAdd13;
  s.omit &= kNo3 | kNo5;
  // A power chord with more than a fifth (and added notes) is a major chord without its third.
  if (s.triad == Triad::Power) {
    if (s.seventh != Seventh::None || s.alter) {
      s.triad = Triad::Major;
      s.omit |= kNo3;
    } else {
      s.omit = 0;
      s.top = 0;
    }
  }
  if (s.triad == Triad::Sus2 || s.triad == Triad::Sus4) s.omit &= static_cast<uint8_t>(~kNo3);
  // The fifth: one altered fifth on a major / minor third is an augmented / diminished triad; both
  // altered fifths stay alterations of a major / minor triad.
  if (s.triad == Triad::Diminished) {
    s.alter &= static_cast<uint16_t>(~kFlat5);
    if (s.alter & kSharp5) {
      s.triad = Triad::Minor;
      s.alter |= kFlat5;
    }
  }
  if (s.triad == Triad::Augmented) {
    s.alter &= static_cast<uint16_t>(~kSharp5);
    if (s.alter & kFlat5) {
      s.triad = Triad::Major;
      s.alter |= kSharp5;
    }
  }
  const uint16_t fifths = s.alter & (kFlat5 | kSharp5);
  if (s.triad == Triad::Minor && fifths == kFlat5) {
    s.triad = Triad::Diminished;
    s.alter &= static_cast<uint16_t>(~kFlat5);
  }
  if (s.triad == Triad::Major && fifths == kSharp5) {
    s.triad = Triad::Augmented;
    s.alter &= static_cast<uint16_t>(~kSharp5);
  }
  // The sixth / seventh.
  if (s.seventh == Seventh::Diminished && s.triad != Triad::Diminished) s.seventh = Seventh::Sixth;
  if (s.seventh == Seventh::Sixth && s.triad == Triad::Diminished) s.seventh = Seventh::Diminished;
  // The top extension.
  if (s.top != 9 && s.top != 11 && s.top != 13) s.top = 0;
  if (s.seventh == Seventh::None || s.seventh == Seventh::Diminished) s.top = 0;
  if (s.seventh == Seventh::Sixth && s.top != 9) s.top = 0;
  if (s.top == 13 && (s.alter & kFlat13)) s.top = 11;
  if (s.top == 11 && (s.alter & kSharp11)) s.top = 9;
  if (s.top == 9 && (s.alter & (kFlat9 | kSharp9))) s.top = 0;
  if (s.seventh == Seventh::Sixth && s.top == 0 && (s.alter & (kFlat9 | kSharp9))) s.top = 0;
  // Added notes the quality already has.
  if (s.top >= 9) s.add &= static_cast<uint16_t>(~kAdd9);
  if (s.top >= 11) s.add &= static_cast<uint16_t>(~kAdd11);
  if (s.top >= 13) s.add &= static_cast<uint16_t>(~kAdd13);
  if (s.triad == Triad::Sus4) s.add &= static_cast<uint16_t>(~kAdd4);
  if (s.triad == Triad::Sus2) s.add &= static_cast<uint16_t>(~kAdd2);
  if (!blackKey(s.root) && (s.bass < 0 || !blackKey(s.bass))) s.flat = false;
  return s;
}

std::string qualityText(const ChordSpell& s) {
  const std::string top = s.top ? std::to_string(s.top) : std::string("7");
  switch (s.triad) {
    case Triad::Power: return "5";
    case Triad::Diminished:
      switch (s.seventh) {
        case Seventh::Minor7: return "m" + top + "b5";
        case Seventh::Major7: return "dimMaj" + top;
        case Seventh::Diminished:
        case Seventh::Sixth: return "dim7";
        default: return "dim";
      }
    case Triad::Augmented:
      switch (s.seventh) {
        case Seventh::Sixth: return s.top == 9 ? "aug69" : "aug6";
        case Seventh::Minor7: return "aug" + top;
        case Seventh::Major7: return "augMaj" + top;
        default: return "aug";
      }
    default: break;
  }
  std::string q = s.triad == Triad::Minor ? "m" : "";
  switch (s.seventh) {
    case Seventh::Sixth: q += s.top == 9 ? "69" : "6"; break;
    case Seventh::Minor7: q += top; break;
    case Seventh::Major7: q += (s.triad == Triad::Minor ? "Maj" : "maj") + top; break;
    default: break;
  }
  if (s.triad == Triad::Sus2) q += "sus2";
  if (s.triad == Triad::Sus4) q += "sus4";
  return q;
}

std::vector<std::string> extensionTokens(const ChordSpell& s) {
  std::vector<std::string> out;
  for (const auto& a : kAlterNames)
    if (s.alter & a.bit) out.push_back(a.text);
  for (const auto& a : kAddNames)
    if (s.add & a.bit) out.push_back(a.text);
  if (s.omit & kNo3) out.push_back("no3");
  if (s.omit & kNo5) out.push_back("no5");
  return out;
}

std::string format(const ChordSpell& in) {
  const ChordSpell s = normalized(in);
  std::string out = noteName(s.root, s.flat) + qualityText(s);
  const bool alt = s.alter == kAltered && s.triad == Triad::Major && s.seventh == Seventh::Minor7 && s.top == 0;
  if (alt) {
    out += "alt";
  } else if (s.alter) {
    out += '(';
    bool first = true;
    for (const auto& a : kAlterNames)
      if (s.alter & a.bit) {
        if (!first) out += ',';
        out += a.text;
        first = false;
      }
    out += ')';
  }
  for (const auto& a : kAddNames)
    if (s.add & a.bit) out += a.text;
  if (s.omit & kNo3) out += "no3";
  if (s.omit & kNo5) out += "no5";
  if (s.bass >= 0) out += "/" + noteName(s.bass, s.flat);
  return out;
}

bool parse(std::string_view text, ChordSpell& out) {
  Cur c{text};
  c.skipSpaces();
  int root = 0;
  bool rootFlat = false;
  const size_t used = parseNote(text.substr(c.i), root, &rootFlat);
  if (!used) return false;
  c.i += used;
  ChordSpell s;
  s.root = root;
  if (!parseQuality(c, s)) return false;
  bool bassFlat = false;
  if (c.eat("/")) {
    c.skipSpaces();
    int b = 0;
    const size_t bu = parseNote(text.substr(c.i), b, &bassFlat);
    if (!bu) return false;
    c.i += bu;
    s.bass = b;
  }
  c.skipSpaces();
  if (!c.end()) return false;
  s.flat = rootFlat || (!blackKey(root) && bassFlat);
  out = normalized(s);
  return true;
}

bool fromParts(int root, std::string_view quality, const std::vector<std::string>& tokens, int bass, bool flat, ChordSpell& out) {
  if (root < 0 || root > 11 || bass < -1 || bass > 11) return false;
  ChordSpell s;
  s.root = root;
  Cur c{quality};
  if (!parseQuality(c, s) || !c.end()) return false;
  for (const auto& t : tokens) {
    Cur tc{t};
    ChordSpell part;
    part.triad = s.triad;
    part.seventh = s.seventh;
    if (!parseQuality(tc, part) || !tc.end()) return false;
    if (part.triad != s.triad && (part.triad == Triad::Sus2 || part.triad == Triad::Sus4)) s.triad = part.triad;
    if (part.seventh != s.seventh && s.seventh == Seventh::None) s.seventh = part.seventh;
    s.alter |= part.alter;
    s.add |= part.add;
    s.omit |= part.omit;
  }
  s.bass = bass;
  s.flat = flat;
  out = normalized(s);
  return true;
}

std::vector<int> tones(const ChordSpell& in) {
  const ChordSpell s = normalized(in);
  std::vector<int> t{0};
  int third = -1;
  switch (s.triad) {
    case Triad::Major:
    case Triad::Augmented: third = 4; break;
    case Triad::Minor:
    case Triad::Diminished: third = 3; break;
    case Triad::Sus2: third = 2; break;
    case Triad::Sus4: third = 5; break;
    default: break;
  }
  if (third >= 0 && !(s.omit & kNo3)) t.push_back(third);
  if (!(s.omit & kNo5)) {
    const int natural = s.triad == Triad::Diminished ? 6 : s.triad == Triad::Augmented ? 8 : 7;
    const bool altered = (s.alter & (kFlat5 | kSharp5)) != 0;
    if (!(altered && natural == 7)) t.push_back(natural);
    if (s.alter & kFlat5) t.push_back(6);
    if (s.alter & kSharp5) t.push_back(8);
  }
  switch (s.seventh) {
    case Seventh::Sixth:
    case Seventh::Diminished: t.push_back(9); break;
    case Seventh::Minor7: t.push_back(10); break;
    case Seventh::Major7: t.push_back(11); break;
    default: break;
  }
  // The top extension's natural notes, unless an alteration replaces them.
  if (s.top >= 9 && !(s.alter & (kFlat9 | kSharp9))) t.push_back(14);
  if ((s.top == 11 || (s.top == 13 && s.triad == Triad::Minor)) && !(s.alter & kSharp11)) t.push_back(17);
  if (s.top == 13 && !(s.alter & kFlat13)) t.push_back(21);
  if (s.alter & kFlat9) t.push_back(13);
  if (s.alter & kSharp9) t.push_back(15);
  if (s.alter & kSharp11) t.push_back(18);
  if (s.alter & kFlat13) t.push_back(20);
  if (s.add & kAdd2) t.push_back(2);
  if (s.add & kAdd4) t.push_back(5);
  if (s.add & kAdd9) t.push_back(14);
  if (s.add & kAdd11) t.push_back(17);
  if (s.add & kAdd13) t.push_back(21);
  std::sort(t.begin(), t.end());
  t.erase(std::unique(t.begin(), t.end()), t.end());
  return t;
}

std::array<bool, 12> pitchClasses(const ChordSpell& in) {
  const ChordSpell s = normalized(in);
  std::array<bool, 12> pcs{};
  for (int st : tones(s)) pcs[static_cast<size_t>(wrap12(s.root + st))] = true;
  if (s.bass >= 0) pcs[static_cast<size_t>(s.bass)] = true;
  return pcs;
}

}  // namespace gl::harmony
