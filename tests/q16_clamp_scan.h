// Gridline - Q-16: finds std::clamp calls in C++ source and classifies their bounds. A call is "constant"
// when both bounds are constant-looking (numeric literals, kName / MACRO_CASE / Enum::Name / XxxCount names,
// std::numeric_limits<T>::max() and friends, sizeof, casts and arithmetic of those, or two DPI-scaled
// literals of the same scale call such as cv.d(4.0f), cv.d(16.0f)); every other call is "risky" (its
// bounds can cross at run time) and must use gl::clampSafe. Used by test_q16_clamp_audit.cpp (the guard)
// and, through its --emit mode, by tools/q16_clamp_sweep.py (the rewrite), so both use one classifier.
#pragma once
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>

namespace q16 {

inline bool identChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// R"( starts a raw string when R stands alone or after an encoding prefix (u8R, uR, UR, LR).
inline bool rawPrefixOk(const std::string& s, size_t i) {
  size_t a = i;
  while (a > 0 && identChar(s[a - 1])) --a;
  const std::string pre = s.substr(a, i - a);
  return pre.empty() || pre == "u8" || pre == "u" || pre == "U" || pre == "L";
}

// Comments, string and character literals blanked to spaces (newlines kept), so offsets and line numbers
// stay those of the original text.
inline std::string stripCode(const std::string& s) {
  std::string o = s;
  const size_t n = s.size();
  auto blank = [&](size_t a, size_t b) {
    for (size_t k = a; k < b && k < n; ++k)
      if (o[k] != '\n') o[k] = ' ';
  };
  size_t i = 0;
  while (i < n) {
    const char c = s[i];
    if (c == '/' && i + 1 < n && s[i + 1] == '/') {
      size_t e = s.find('\n', i);
      if (e == std::string::npos) e = n;
      blank(i, e), i = e;
    } else if (c == '/' && i + 1 < n && s[i + 1] == '*') {
      size_t e = s.find("*/", i + 2);
      e = e == std::string::npos ? n : e + 2;
      blank(i, e), i = e;
    } else if (c == 'R' && i + 1 < n && s[i + 1] == '"' && rawPrefixOk(s, i)) {
      const size_t open = s.find('(', i + 2);
      if (open == std::string::npos) {
        ++i;
        continue;
      }
      const std::string close = ")" + s.substr(i + 2, open - i - 2) + "\"";
      size_t e = s.find(close, open + 1);
      e = e == std::string::npos ? n : e + close.size();
      blank(i + 1, e), i = e;
    } else if (c == '"' || (c == '\'' && !(i > 0 && std::isxdigit(static_cast<unsigned char>(s[i - 1])) && i + 1 < n &&
                                             std::isxdigit(static_cast<unsigned char>(s[i + 1]))))) {
      // A quote between two hex digits is a digit separator (1'000), not a character literal.
      size_t e = i + 1;
      while (e < n && s[e] != c && s[e] != '\n') e += s[e] == '\\' ? 2 : 1;
      e = e < n ? e + 1 : n;
      blank(i + 1, e > 0 ? e - 1 : e), i = e;
    } else {
      ++i;
    }
  }
  return o;
}

inline std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

// Recursive-descent check of a bound: constant-looking or not, and its value when it is made of literals only.
class Bound {
 public:
  explicit Bound(const std::string& e) : s_(e) {}
  bool constant(bool* known, double* value) {
    p_ = 0;
    Val v = expr();
    skip();
    if (!v.ok || p_ != s_.size()) return false;
    if (known) *known = v.known;
    if (value) *value = v.v;
    return true;
  }

 private:
  struct Val {
    bool ok = false, known = false;
    double v = 0;
  };
  const std::string& s_;
  size_t p_ = 0;

  void skip() {
    while (p_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[p_]))) ++p_;
  }
  bool eat(const char* t) {
    skip();
    const size_t l = std::char_traits<char>::length(t);
    if (s_.compare(p_, l, t) != 0) return false;
    p_ += l;
    return true;
  }
  char peek() {
    skip();
    return p_ < s_.size() ? s_[p_] : '\0';
  }
  static Val bin(Val a, Val b, char op) {
    Val r;
    r.ok = a.ok && b.ok;
    r.known = a.known && b.known;
    if (!r.known) return r;
    switch (op) {
      case '+': r.v = a.v + b.v; break;
      case '-': r.v = a.v - b.v; break;
      case '*': r.v = a.v * b.v; break;
      case '/': r.known = b.v != 0, r.v = r.known ? a.v / b.v : 0; break;
      default: r.known = false;  // % | & << >>: constant, value not tracked
    }
    return r;
  }
  Val expr() {
    Val a = term();
    while (a.ok) {
      skip();
      if (s_.compare(p_, 2, "<<") == 0 || s_.compare(p_, 2, ">>") == 0) {
        p_ += 2, a = bin(a, term(), 's');
      } else if (peek() == '+' || peek() == '-' || peek() == '|' || (peek() == '&' && s_.compare(p_, 2, "&&") != 0)) {
        const char op = s_[p_++];
        a = bin(a, term(), op);
      } else {
        break;
      }
    }
    return a;
  }
  Val term() {
    Val a = unary();
    while (a.ok && (peek() == '*' || peek() == '/' || peek() == '%')) {
      const char op = s_[p_++];
      a = bin(a, unary(), op);
    }
    return a;
  }
  Val unary() {
    const char c = peek();
    if (c == '-' || c == '+' || c == '~') {
      ++p_;
      Val v = unary();
      if (c == '-') v.v = -v.v;
      if (c == '~') v.known = false;
      return v;
    }
    return primary();
  }
  static bool typeWord(const std::string& w) {
    static const char* const kTypes[] = {"float", "double", "int", "long", "short", "unsigned", "signed", "char", "size_t", "ptrdiff_t",
                                         "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "std"};
    for (const char* t : kTypes)
      if (w == t) return true;
    return false;
  }
  // Skips a balanced <...> at p_ (p_ on '<'); false when unbalanced.
  bool skipAngles() {
    int d = 0;
    for (; p_ < s_.size(); ++p_) {
      if (s_[p_] == '<') ++d;
      if (s_[p_] == '>' && --d == 0) {
        ++p_;
        return true;
      }
      if (s_[p_] == '(' || s_[p_] == ';') return false;
    }
    return false;
  }
  // Skips a balanced (...) at p_ (p_ on '(').
  bool skipParens() {
    int d = 0;
    for (; p_ < s_.size(); ++p_) {
      if (s_[p_] == '(') ++d;
      if (s_[p_] == ')' && --d == 0) {
        ++p_;
        return true;
      }
    }
    return false;
  }
  Val number() {
    Val v;
    const size_t a = p_;
    if (s_.compare(p_, 2, "0x") == 0 || s_.compare(p_, 2, "0X") == 0) {
      p_ += 2;
      while (p_ < s_.size() && (std::isxdigit(static_cast<unsigned char>(s_[p_])) || s_[p_] == '\'')) ++p_;
    } else {
      while (p_ < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[p_])) || s_[p_] == '.' || s_[p_] == '\'')) ++p_;
      if (p_ < s_.size() && (s_[p_] == 'e' || s_[p_] == 'E')) {
        ++p_;
        if (p_ < s_.size() && (s_[p_] == '+' || s_[p_] == '-')) ++p_;
        while (p_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[p_]))) ++p_;
      }
    }
    std::string t;
    for (size_t k = a; k < p_; ++k)
      if (s_[k] != '\'') t += s_[k];
    while (p_ < s_.size() && std::string("fFlLuU").find(s_[p_]) != std::string::npos) ++p_;
    if (p_ < s_.size() && identChar(s_[p_])) return v;  // 1ms, 2_x: not a plain literal
    v.ok = v.known = true;
    v.v = std::strtod(t.c_str(), nullptr);
    if (t.size() > 2 && (t[1] == 'x' || t[1] == 'X')) v.v = static_cast<double>(std::strtoull(t.c_str(), nullptr, 16));
    return v;
  }
  static bool constName(const std::string& last, bool qualified) {
    if (last.size() >= 2 && last[0] == 'k' && std::isupper(static_cast<unsigned char>(last[1])))
      return true;  // kName
    // MACRO_CASE (with an underscore: a short all-caps local such as TB or N is often a run-time value).
    bool caps = last.find('_') != std::string::npos, letter = false;
    for (char c : last) {
      if (std::islower(static_cast<unsigned char>(c))) caps = false;
      if (std::isalpha(static_cast<unsigned char>(c))) letter = true;
    }
    if (caps && letter) return true;
    if (std::isupper(static_cast<unsigned char>(last[0])) && last.size() > 5 && last.compare(last.size() - 5, 5, "Count") == 0) return true;
    return qualified && std::isupper(static_cast<unsigned char>(last[0]));  // Enum::Name
  }
  Val primary() {
    Val bad;
    const char c = peek();
    if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && p_ + 1 < s_.size() && std::isdigit(static_cast<unsigned char>(s_[p_ + 1]))))
      return number();
    if (c == '(') {
      // A C-style cast "(float)x" or a parenthesised expression.
      const size_t save = p_;
      ++p_;
      skip();
      size_t w = p_;
      while (w < s_.size() && (identChar(s_[w]) || s_[w] == ':' || s_[w] == ' ')) ++w;
      const std::string inner = trim(s_.substr(p_, w - p_));
      if (w < s_.size() && s_[w] == ')' && !inner.empty() && typeWord(inner.substr(0, inner.find_first_of(" :")))) {
        p_ = w + 1;
        Val v = unary();
        return v;
      }
      p_ = save + 1;
      Val v = expr();
      if (!eat(")")) return bad;
      return v;
    }
    if (!(identChar(c) || c == ':')) return bad;
    // A (qualified) name.
    std::string name, last;
    bool qualified = false;
    for (;;) {
      if (eat("::")) {
        qualified = qualified || !name.empty();
        name += "::";
      }
      skip();
      const size_t a = p_;
      while (p_ < s_.size() && identChar(s_[p_])) ++p_;
      if (p_ == a) return bad;
      last = s_.substr(a, p_ - a);
      if (std::isdigit(static_cast<unsigned char>(last[0]))) return bad;
      name += last;
      skip();
      if (name == "std::numeric_limits" && peek() == '<') {
        if (!skipAngles()) return bad;
        name += "<>";
      }
      if (s_.compare(p_, 2, "::") != 0) break;
    }
    skip();
    if (last == "static_cast" && peek() == '<') {
      if (!skipAngles() || peek() != '(') return bad;
      ++p_;
      Val v = expr();
      if (!eat(")")) return bad;
      return v;
    }
    if (name.rfind("std::numeric_limits<>::", 0) == 0) {
      if (!(last == "max" || last == "min" || last == "lowest" || last == "infinity" || last == "epsilon")) return bad;
      if (!eat("(") || !eat(")")) return bad;
      Val v;
      v.ok = true;
      return v;
    }
    if (name == "sizeof" || name == "alignof") {
      if (peek() != '(' || !skipParens()) return bad;
      Val v;
      v.ok = true;
      return v;
    }
    if (peek() == '(') {
      // Functional cast float(x), int64_t(x), std::int64_t(x); any other call is not constant.
      if (!typeWord(last)) return bad;
      ++p_;
      Val v = expr();
      if (!eat(")")) return bad;
      return v;
    }
    if (peek() == '.' || peek() == '[' || peek() == '<' || s_.compare(p_, 2, "->") == 0) return bad;
    if (!constName(last, qualified)) return bad;
    Val v;
    v.ok = true;
    return v;
  }
};

// "cv.d(4.0f)" / "c->d(4)": the scale object and the literal, else false.
inline bool scaledLiteral(const std::string& e, std::string* obj, double* lit) {
  const std::string t = trim(e);
  size_t p = 0;
  while (p < t.size() && identChar(t[p])) ++p;
  if (p == 0) return false;
  size_t q = p;
  if (t.compare(q, 1, ".") == 0)
    ++q;
  else if (t.compare(q, 2, "->") == 0)
    q += 2;
  else
    return false;
  if (t.compare(q, 2, "d(") != 0 || t.back() != ')') return false;
  bool known = false;
  double v = 0;
  const std::string arg = t.substr(q + 2, t.size() - q - 3);
  if (!Bound(arg).constant(&known, &v) || !known || v < 0) return false;
  *obj = t.substr(0, p);
  *lit = v;
  return true;
}

struct Call {
  size_t pos = 0;   // offset of "std::clamp"
  int line = 0;     // 1-based
  std::string text;  // the call, whitespace collapsed
  bool risky = false;
  bool inverted = false;  // constant bounds that cross
};

struct Result {
  std::vector<Call> calls;
  std::vector<std::string> errors;  // parse failures, banned using-declarations
};

inline int lineOf(const std::string& s, size_t pos) {
  int l = 1;
  for (size_t k = 0; k < pos && k < s.size(); ++k) l += s[k] == '\n';
  return l;
}

// Classifies the two bounds of one call.
inline void classify(const std::string& lo, const std::string& hi, Call* c) {
  bool kl = false, kh = false;
  double vl = 0, vh = 0;
  if (Bound(lo).constant(&kl, &vl) && Bound(hi).constant(&kh, &vh)) {
    c->risky = false;
    c->inverted = kl && kh && vh < vl;
    return;
  }
  std::string ol, oh;
  if (scaledLiteral(lo, &ol, &vl) && scaledLiteral(hi, &oh, &vh) && ol == oh) {
    c->risky = false;
    c->inverted = vh < vl;
    return;
  }
  c->risky = true;
}

inline Result scan(const std::string& src) {
  Result r;
  const std::string s = stripCode(src);
  const std::string key = "std::clamp";
  for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + key.size())) {
    if (at > 0 && identChar(s[at - 1])) continue;
    size_t p = at + key.size();
    if (p < s.size() && identChar(s[p])) continue;
    while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    if (p < s.size() && s[p] == '<') {
      int d = 0;
      for (; p < s.size(); ++p) {
        if (s[p] == '<') ++d;
        if (s[p] == '>' && --d == 0) break;
      }
      ++p;
      while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    }
    if (p >= s.size() || s[p] != '(') {
      if (at >= 6 && s.compare(at - 6, 6, "using ") == 0) continue;  // reported below
      r.errors.push_back("line " + std::to_string(lineOf(s, at)) + ": std::clamp not called (taken as a function?)");
      continue;
    }
    // Split the arguments at top-level commas.
    std::vector<std::string> args(1);
    int d = 0;
    size_t e = p;
    for (; e < s.size(); ++e) {
      const char c = s[e];
      if (c == '(' || c == '[' || c == '{') {
        if (d++ == 0) continue;
      } else if (c == ')' || c == ']' || c == '}') {
        if (--d == 0) break;
      } else if (c == ',' && d == 1) {
        args.emplace_back();
        continue;
      }
      args.back() += c;
    }
    Call call;
    call.pos = at;
    call.line = lineOf(s, at);
    for (size_t k = at; k <= e && k < s.size(); ++k) {
      const char c = std::isspace(static_cast<unsigned char>(s[k])) ? ' ' : s[k];
      if (!(c == ' ' && !call.text.empty() && call.text.back() == ' ')) call.text += c;
    }
    if (args.size() != 3) {
      r.errors.push_back("line " + std::to_string(call.line) + ": cannot split into 3 arguments: " + call.text);
      continue;
    }
    classify(args[1], args[2], &call);
    r.calls.push_back(call);
  }
  // Banned: an unqualified clamp could slip past the scan.
  for (const char* ban : {"using std::clamp", "using namespace std;"}) {
    for (size_t at = s.find(ban); at != std::string::npos; at = s.find(ban, at + 1))
      r.errors.push_back("line " + std::to_string(lineOf(s, at)) + ": '" + ban + "' is not allowed in src/ (Q-16)");
  }
  return r;
}

}  // namespace q16
