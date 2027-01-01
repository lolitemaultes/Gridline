// Gridline — K-482 H1: the GSF path grammar, see GsfPath.h.
#include "GsfPath.h"

#include <cctype>

namespace gl::gsf {
namespace {

bool fail(std::string* err, const std::string& why) {
  if (err) *err = why;
  return false;
}
bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

// A segment name: camelCase, starts lower, letters and digits, may hold one "{n}" (parameter templates) and,
// after it with something between, one "{m}" (a second number: "pad{n}Layer{m}On"), and "." for namespaced
// names ("panel.trackRack", "contextMenu.strip": a dot joins two camelCase words).
bool nameOk(const std::string& s, std::string* err) {
  if (s.empty()) return fail(err, "empty segment");
  if (!lower(s[0])) return fail(err, "segment '" + s + "' must start with a lower-case letter");
  int braces = 0;
  size_t nEnd = 0;  // just past "{n}"
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (alnum(c)) continue;
    if (c == '.' && i + 1 < s.size() && lower(s[i + 1]) && s[i - 1] != '.') continue;
    if (c == '{' && s.compare(i, 3, "{n}") == 0 && braces == 0) {
      ++braces, i += 2, nEnd = i + 1;
      continue;
    }
    if (c == '{' && s.compare(i, 3, "{m}") == 0 && braces == 1 && i > nEnd) {
      ++braces, i += 2;
      continue;
    }
    return fail(err, "segment '" + s + "' has '" + std::string(1, c) + "'");
  }
  return true;
}

// An id part "kind:id" (id = letters/digits/./-/_ or "*").
bool idPartOk(const std::string& s, std::string* err) {
  size_t colon = s.find(':');
  if (colon == std::string::npos) return fail(err, "id '" + s + "' needs kind:id");
  std::string kind = s.substr(0, colon), id = s.substr(colon + 1);
  if (kind.empty() || !lower(kind[0])) return fail(err, "id kind '" + kind + "' must be camelCase");
  for (char c : kind)
    if (!alnum(c) && c != '.') return fail(err, "id kind '" + kind + "' has '" + std::string(1, c) + "'");
  if (id.empty()) return fail(err, "empty id in '" + s + "'");
  if (id == "*") return true;
  for (char c : id)
    if (!alnum(c) && c != '.' && c != '-' && c != '_') return fail(err, "id '" + id + "' has '" + std::string(1, c) + "'");
  return true;
}

bool keyOk(const std::string& k, std::string* err) {
  if (k.empty()) return fail(err, "empty [ ]");
  if (k[0] == '#' || k[0] == '~') {
    std::string rest = k.substr(1);
    size_t a = 0;
    while (true) {
      size_t b = rest.find('/', a);
      if (!idPartOk(rest.substr(a, b == std::string::npos ? std::string::npos : b - a), err)) return false;
      if (b == std::string::npos) break;
      a = b + 1;
    }
    return true;
  }
  // A type key (plugin[gl.plasma]): starts with a letter (a bare number is a position, never an id), then
  // letters, digits, '.', '-', '_'.
  if (!((k[0] >= 'a' && k[0] <= 'z') || (k[0] >= 'A' && k[0] <= 'Z'))) return fail(err, "key '" + k + "' is a position; use [#kind:id]");
  for (char c : k)
    if (!alnum(c) && c != '.' && c != '-' && c != '_') return fail(err, "key '" + k + "' has '" + std::string(1, c) + "'");
  return true;
}

}  // namespace

bool parse(const std::string& text, Path& out, std::string* err) {
  out = Path{};
  if (text.empty()) return fail(err, "empty path");
  std::string body = text;
  size_t colon = text.find(':');
  size_t firstSlash = text.find('/'), firstBracket = text.find('[');
  if (colon != std::string::npos && colon < firstSlash && colon < firstBracket) {
    out.prefix = text.substr(0, colon);
    body = text.substr(colon + 1);
    if (out.prefix != "cmd" && out.prefix != "type" && out.prefix != "block") return fail(err, "unknown prefix '" + out.prefix + "'");
    if (body.empty()) return fail(err, "nothing after '" + out.prefix + ":'");
    if (out.prefix != "block") {  // cmd:file.save, type:knob.bipolar: dotted camelCase words, kept whole
      for (size_t i = 0; i < body.size(); ++i) {
        size_t dot = body.find('.', i);
        std::string w = body.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
        if (!nameOk(w, err)) return false;
        if (dot == std::string::npos) break;
        i = dot;
      }
      out.rest = body;
      return true;
    }
  }
  size_t i = 0;
  while (true) {
    Segment s;
    size_t j = i;
    while (j < body.size() && body[j] != '/' && body[j] != '[') ++j;
    s.name = body.substr(i, j - i);
    if (!nameOk(s.name, err)) return false;
    if (j < body.size() && body[j] == '[') {
      // the key runs to the matching ']' (ids may hold '/': #mixer:3/fx:2)
      size_t close = body.find(']', j);
      if (close == std::string::npos) return fail(err, "missing ']'");
      s.key = body.substr(j + 1, close - j - 1);
      if (!keyOk(s.key, err)) return false;
      j = close + 1;
      if (j < body.size() && body[j] != '/') return fail(err, "text after ']'");
    }
    out.segs.push_back(std::move(s));
    if (j >= body.size()) break;
    i = j + 1;  // past '/'
    if (i >= body.size()) return fail(err, "path ends with '/'");
  }
  return true;
}

std::string format(const Path& p) {
  std::string s;
  if (!p.prefix.empty()) s = p.prefix + ":";
  if (!p.rest.empty()) return s + p.rest;
  for (size_t i = 0; i < p.segs.size(); ++i) {
    if (i) s += '/';
    s += p.segs[i].name;
    if (!p.segs[i].key.empty()) s += "[" + p.segs[i].key + "]";
  }
  return s;
}

bool valid(const std::string& text, std::string* err) {
  Path p;
  if (!parse(text, p, err)) return false;
  if (format(p) != text) return fail(err, "not in canonical form");
  return true;
}

std::string templateOf(const std::string& path) {
  Path p;
  if (!parse(path, p)) return path;
  for (auto& s : p.segs) {
    if (s.key.empty() || (s.key[0] != '#' && s.key[0] != '~')) continue;
    std::string k(1, s.key[0]);
    size_t a = 1;
    while (true) {
      size_t b = s.key.find('/', a);
      std::string part = s.key.substr(a, b == std::string::npos ? std::string::npos : b - a);
      k += part.substr(0, part.find(':')) + ":*";
      if (b == std::string::npos) break;
      k += '/';
      a = b + 1;
    }
    s.key = k;
  }
  return format(p);
}

bool matches(const std::string& pattern, const std::string& path) {
  if (pattern == path) return true;
  Path a, b;
  if (!parse(pattern, a) || !parse(path, b)) return false;
  if (a.prefix != b.prefix || a.rest != b.rest || a.segs.size() != b.segs.size()) return false;
  for (size_t i = 0; i < a.segs.size(); ++i) {
    if (a.segs[i].name != b.segs[i].name) return false;
    if (a.segs[i].key == b.segs[i].key) continue;
    if (a.segs[i].key.empty() || (a.segs[i].key[0] != '#' && a.segs[i].key[0] != '~')) return false;
    // the pattern's key with '*' ids must equal the path's key's template
    Segment t = b.segs[i];
    Path one{"", {t}, ""};
    Path tp;
    parse(templateOf(format(one)), tp);
    if (tp.segs.empty() || tp.segs[0].key != a.segs[i].key) return false;
  }
  return true;
}

bool transient(const std::string& path) {
  Path p;
  if (!parse(path, p)) return false;
  for (const Segment& s : p.segs)
    if (!s.key.empty() && s.key[0] == '~') return true;
  return false;
}

bool savable(const std::string& path, std::string* err) {
  if (!valid(path, err)) return false;
  Path p;
  parse(path, p);
  for (const Segment& s : p.segs)
    if (!s.key.empty() && s.key[0] == '~' && s.key.find(":*") == std::string::npos)
      return fail(err, "transient key [" + s.key + "] can't be saved (use its template [~kind:*] or a stable id)");
  return true;
}

std::string parentOf(const std::string& path) {
  Path p;
  if (!parse(path, p) || !p.rest.empty() || p.segs.size() < 2) return "";
  p.segs.pop_back();
  return format(p);
}

std::string camel(const std::string& words) {
  std::string out;
  bool startWord = true;
  int depth = 0;
  for (size_t i = 0; i < words.size(); ++i) {
    char c = words[i];
    if (c == '(') { ++depth; continue; }
    if (c == ')') { if (depth) --depth; startWord = true; continue; }
    if (depth) continue;
    if (!alnum(c)) { startWord = true; continue; }
    if (startWord) {
      bool digit = c >= '0' && c <= '9';
      if (out.empty() && digit) out += 'n';
      out += out.empty() ? static_cast<char>(std::tolower(static_cast<unsigned char>(c)))
                         : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      startWord = false;
      // An all-caps word ("LFO", "EQ") reads as one word: lower its tail.
      size_t j = i + 1;
      while (j < words.size() && alnum(words[j]) && !(words[j] >= 'a' && words[j] <= 'z')) ++j;
      bool allCaps = j > i + 1 && (j >= words.size() || !alnum(words[j]));
      if (allCaps) {
        for (size_t k = i + 1; k < j; ++k) {
          // keep a digit boundary as is ("LFO2" -> "lfo2")
          out += static_cast<char>(std::tolower(static_cast<unsigned char>(words[k])));
        }
        i = j - 1;
      }
      continue;
    }
    out += c;
  }
  return out;
}

}  // namespace gl::gsf
