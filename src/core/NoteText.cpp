// Gridline — c080 notes: note text parser, serializer and edits (see NoteText.h).
#include "NoteText.h"
#include "ClampSafe.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gl::notetext {

// ===================================================================== small helpers

bool isSpaceCp(uint32_t cp) { return cp == ' ' || cp == '\t' || cp == 0xA0 || cp == 0x3000; }
static bool isSpaceByte(char c) { return c == ' ' || c == '\t'; }
static bool isPunct(char c) {
  const unsigned char u = static_cast<unsigned char>(c);
  return (u >= 33 && u <= 47) || (u >= 58 && u <= 64) || (u >= 91 && u <= 96) || (u >= 123 && u <= 126);
}
static bool isDigit(char c) { return c >= '0' && c <= '9'; }
// U+2060 WORD JOINER: an invisible mark boundary the serializer puts between a closing and an
// opening delimiter run of the same character ("*a*\u2060**b**"). It shows nothing, keeps no cell,
// and counts as a space for the delimiters beside it (no opener before it, no closer after it).
// A delimiter run right after it only opens. U+2063 INVISIBLE SEPARATOR is its pair: a run right
// before it only closes. With them the exact serializer writes any marks, on any characters
// (spaces, punctuation), without the delimiter rules getting in the way. A literal one is "\" + it.
static constexpr char kSep[] = "\xE2\x81\xA0";
static constexpr char kSepC[] = "\xE2\x81\xA3";
static bool sepAt(std::string_view s, size_t i) { return i + 3 <= s.size() && s.compare(i, 3, kSep) == 0; }
static bool escapedAt(std::string_view s, size_t i) {  // an odd run of backslashes ends right before i
  size_t n = 0;
  while (n < i && s[i - 1 - n] == '\\') ++n;
  return n % 2 == 1;
}
static bool sepBefore(std::string_view s, size_t i) { return i >= 3 && s.compare(i - 3, 3, kSep) == 0 && !escapedAt(s, i - 3); }
static bool sepCAt(std::string_view s, size_t i) { return i + 3 <= s.size() && s.compare(i, 3, kSepC) == 0; }
static bool sepCBefore(std::string_view s, size_t i) { return i >= 3 && s.compare(i - 3, 3, kSepC) == 0 && !escapedAt(s, i - 3); }
static bool anySepAt(std::string_view s, size_t i) { return sepAt(s, i) || sepCAt(s, i); }

// Decodes one code point at s[i] (bad bytes: the byte itself, length 1).
static uint32_t decode(std::string_view s, size_t i, size_t* len) {
  const auto b = [&](size_t k) { return static_cast<unsigned char>(s[k]); };
  const unsigned char c = b(i);
  auto cont = [&](size_t k) { return k < s.size() && (b(k) & 0xC0) == 0x80; };
  if (c < 0x80) {
    *len = 1;
    return c;
  }
  if ((c & 0xE0) == 0xC0 && cont(i + 1)) {
    *len = 2;
    return (static_cast<uint32_t>(c & 0x1F) << 6) | (b(i + 1) & 0x3F);
  }
  if ((c & 0xF0) == 0xE0 && cont(i + 1) && cont(i + 2)) {
    *len = 3;
    return (static_cast<uint32_t>(c & 0x0F) << 12) | (static_cast<uint32_t>(b(i + 1) & 0x3F) << 6) | (b(i + 2) & 0x3F);
  }
  if ((c & 0xF8) == 0xF0 && cont(i + 1) && cont(i + 2) && cont(i + 3)) {
    *len = 4;
    return (static_cast<uint32_t>(c & 0x07) << 18) | (static_cast<uint32_t>(b(i + 1) & 0x3F) << 12) |
           (static_cast<uint32_t>(b(i + 2) & 0x3F) << 6) | (b(i + 3) & 0x3F);
  }
  *len = 1;
  return 0xDC00u | c;  // a lone byte keeps its value in a private range (written back as the byte)
}

std::string utf8(uint32_t cp) {
  std::string o;
  if ((cp & 0xFFFFFF00u) == 0xDC00u) {  // a lone byte (see decode)
    o += static_cast<char>(cp & 0xFF);
  } else if (cp < 0x80) {
    o += static_cast<char>(cp);
  } else if (cp < 0x800) {
    o += static_cast<char>(0xC0 | (cp >> 6));
    o += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    o += static_cast<char>(0xE0 | (cp >> 12));
    o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    o += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    o += static_cast<char>(0xF0 | (cp >> 18));
    o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    o += static_cast<char>(0x80 | (cp & 0x3F));
  }
  return o;
}

const char* hlName(Hl h) {
  switch (h) {
    case Hl::Amber: return "amber";
    case Hl::Green: return "green";
    case Hl::Blue: return "blue";
    case Hl::Pink: return "pink";
    default: return "";
  }
}
Hl hlFromName(std::string_view s) {
  if (s == "amber") return Hl::Amber;
  if (s == "green") return Hl::Green;
  if (s == "blue") return Hl::Blue;
  if (s == "pink") return Hl::Pink;
  return Hl::None;
}

namespace {
struct SchemeName {
  RefKind k;
  const char* s;
};
constexpr SchemeName kSchemes[] = {
    {RefKind::File, "gl:file/"},     {RefKind::Folder, "gl:folder/"}, {RefKind::Channel, "gl:ch/"},   {RefKind::Pattern, "gl:pat/"},
    {RefKind::Mixer, "gl:mix/"},     {RefKind::Marker, "gl:marker/"}, {RefKind::Time, "gl:t/"},       {RefKind::Track, "gl:track/"},
    {RefKind::Clip, "gl:clip/"},     {RefKind::Automation, "gl:auto/"}, {RefKind::Slot, "gl:slot/"},  {RefKind::Plugin, "gl:plugin/"},
    {RefKind::Lfo, "gl:lfo/"},       {RefKind::Room, "gl:room/"},     {RefKind::Workspace, "gl:ws/"}, {RefKind::Region, "gl:region/"},
    {RefKind::Param, "gl:param/"},   {RefKind::Scene, "gl:scene/"},   {RefKind::Cell, "gl:cell/"},    {RefKind::PItem, "gl:pitem/"},
    {RefKind::View, "gl:view/"},     {RefKind::Chord, "gl:chord/"},
};
bool startsWith(std::string_view s, std::string_view p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }
bool validTarget(std::string_view t) {
  if (t.empty()) return false;
  for (char c : t)
    if (isSpaceByte(c) || c == '\n') return false;
  return startsWith(t, "http://") || startsWith(t, "https://") || startsWith(t, "mailto:") || startsWith(t, "gl:");
}
}  // namespace

RefKind refKindOf(std::string_view target) {
  if (!startsWith(target, "gl:")) return RefKind::Url;
  for (const auto& s : kSchemes)
    if (startsWith(target, s.s)) return s.k;
  return RefKind::Unknown;
}
const char* refScheme(RefKind k) {
  for (const auto& s : kSchemes)
    if (s.k == k) return s.s;
  return "";
}

std::string encodeTarget(std::string_view s) {
  static const char* hex = "0123456789ABCDEF";
  std::string o;
  for (char c : s) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (u <= 32 || c == '(' || c == ')' || c == '[' || c == ']' || c == '%' || c == '\\' || u == 127) {
      o += '%';
      o += hex[u >> 4];
      o += hex[u & 15];
    } else {
      o += c;
    }
  }
  return o;
}
std::string decodeTarget(std::string_view s) {
  std::string o;
  auto hv = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && hv(s[i + 1]) >= 0 && hv(s[i + 2]) >= 0) {
      o += static_cast<char>(hv(s[i + 1]) * 16 + hv(s[i + 2]));
      i += 2;
    } else {
      o += s[i];
    }
  }
  return o;
}
std::vector<std::string> targetParts(std::string_view target) {
  std::vector<std::string> out;
  size_t p = target.find('/');
  if (p == std::string_view::npos) return out;
  std::string_view body = target.substr(p + 1);
  if (refKindOf(target) == RefKind::File || refKindOf(target) == RefKind::Folder || refKindOf(target) == RefKind::Plugin) {
    out.push_back(decodeTarget(body));  // one part: the whole path / type
    return out;
  }
  size_t a = 0;
  while (true) {
    size_t b = body.find('/', a);
    out.push_back(decodeTarget(body.substr(a, b == std::string_view::npos ? std::string_view::npos : b - a)));
    if (b == std::string_view::npos) break;
    a = b + 1;
  }
  return out;
}

static std::string escapeLabel(std::string_view s) {
  std::string o;
  for (char c : s) {
    if (c == '\\' || c == '[' || c == ']') o += '\\';
    if (c == '\n') {
      o += ' ';
      continue;
    }
    o += c;
  }
  return o;
}
std::string refMarkup(const Ref& r) { return "[" + escapeLabel(r.label) + "](" + r.target + ")"; }

// ===================================================================== inline parser

namespace {

struct Node {
  bool delim = false;
  std::vector<Cell> cells;  // text
  // delimiter run
  char ch = 0;
  uint32_t s0 = 0;
  int n = 0, rem = 0, usedL = 0, usedR = 0;
  bool canOpen = false, canClose = false, active = true;
  Hl hl = Hl::None;          // '=' opener's colour
  uint32_t hlS0 = 0, hlS1 = 0;  // its "{name}" bytes
  bool hlUsed = false;
  uint8_t marks = 0;
  Hl mhl = Hl::None;
};

struct Inline {
  std::string_view s;
  uint32_t base;  // absolute offset of s[0]
  std::vector<Node> nodes;
  std::vector<Ref>* refs;

  Node& text() {
    if (nodes.empty() || nodes.back().delim) nodes.emplace_back();
    return nodes.back();
  }
  void lit(size_t i, size_t len, uint32_t cp, uint8_t marks = 0, int16_t ref = -1) {
    Cell c;
    c.s0 = base + static_cast<uint32_t>(i);
    c.s1 = base + static_cast<uint32_t>(i + len);
    c.cp = cp;
    c.marks = marks;
    c.ref = ref;
    text().cells.push_back(c);
  }
  // A link at s[i] == '['. Returns the end (exclusive) or 0.
  size_t link(size_t i, size_t e) {
    size_t j = i + 1;
    std::string label;
    std::vector<std::pair<size_t, size_t>> lab;  // (pos, len) of each label character's source
    while (j < e && s[j] != ']') {
      if (s[j] == '\n') return 0;
      if (s[j] == '[') return 0;
      if (s[j] == '\\' && j + 1 < e && isPunct(s[j + 1])) {
        lab.push_back({j, 2});
        label += s[j + 1];
        j += 2;
        continue;
      }
      size_t len = 1;
      decode(s, j, &len);
      lab.push_back({j, len});
      label.append(s.substr(j, len));
      j += len;
    }
    if (j >= e || j + 1 >= e || s[j + 1] != '(') return 0;
    size_t k = j + 2;
    for (int depth = 0; k < e; ++k) {
      if (s[k] == '(') ++depth;
      if (s[k] == ')' && depth-- == 0) break;
    }
    if (k >= e) return 0;
    std::string_view target = s.substr(j + 2, k - j - 2);
    if (!validTarget(target) || lab.empty()) return 0;
    Ref r;
    r.target = std::string(target);
    r.label = label;
    r.kind = refKindOf(target);
    r.atomic = r.kind != RefKind::Url;
    refs->push_back(r);
    const int16_t idx = static_cast<int16_t>(refs->size() - 1);
    if (r.atomic) {
      Cell c;
      c.s0 = base + static_cast<uint32_t>(i);
      c.s1 = base + static_cast<uint32_t>(k + 1);
      c.cp = 0;
      c.ref = idx;
      text().cells.push_back(c);
    } else {
      for (auto [p, len] : lab) {
        size_t l2 = 1;
        const uint32_t cp = len == 2 && s[p] == '\\' ? static_cast<uint32_t>(static_cast<unsigned char>(s[p + 1])) : decode(s, p, &l2);
        lit(p, len, cp, 0, idx);
      }
    }
    return k + 1;
  }
  // A bare http(s):// link at i. Returns the end or 0.
  size_t autolink(size_t i, size_t e) {
    std::string_view rest = s.substr(i, e - i);
    if (!startsWith(rest, "http://") && !startsWith(rest, "https://")) return 0;
    if (i > 0 && !isSpaceByte(s[i - 1]) && s[i - 1] != '(') return 0;
    size_t j = i;
    int depth = 0;
    while (j < e && !isSpaceByte(s[j])) {
      if (s[j] == '(') ++depth;
      if (s[j] == ')' && --depth < 0) break;
      if (s[j] == '[' || s[j] == ']' || s[j] == '`') break;
      ++j;
    }
    while (j > i && std::strchr(".,;:!?'\"*~=", s[j - 1])) --j;
    const size_t schemeEnd = startsWith(rest, "https://") ? 8 : 7;
    if (j <= i + schemeEnd) return 0;
    Ref r;
    r.target = std::string(s.substr(i, j - i));
    r.label = r.target;
    r.kind = RefKind::Url;
    refs->push_back(r);
    const int16_t idx = static_cast<int16_t>(refs->size() - 1);
    for (size_t p = i; p < j;) {
      size_t len = 1;
      const uint32_t cp = decode(s, p, &len);
      lit(p, len, cp, 0, idx);
      p += len;
    }
    return j;
  }

  void tokenize(size_t b, size_t e) {
    size_t i = b;
    while (i < e) {
      const char c = s[i];
      if (c == '\\' && i + 1 < e && isPunct(s[i + 1])) {
        lit(i, 2, static_cast<unsigned char>(s[i + 1]));
        i += 2;
        continue;
      }
      if (c == '\\' && anySepAt(s.substr(0, e), i + 1)) {  // a literal separator character
        lit(i, 4, static_cast<uint32_t>(sepAt(s, i + 1) ? 0x2060 : 0x2063));
        i += 4;
        continue;
      }
      if (anySepAt(s.substr(0, e), i)) {  // a mark boundary: no cell; ends the text run
        nodes.emplace_back();
        nodes.back().delim = true;  // an empty, inactive delimiter keeps runs apart
        nodes.back().active = false;
        nodes.back().s0 = base + static_cast<uint32_t>(i);
        i += 3;
        continue;
      }
      if (c == '`') {
        size_t n = 0;
        while (i + n < e && s[i + n] == '`') ++n;
        // closing run of exactly n
        size_t j = i + n;
        size_t close = std::string_view::npos;
        while (j < e) {
          if (s[j] == '`') {
            size_t m = 0;
            while (j + m < e && s[j + m] == '`') ++m;
            if (m == n) {
              close = j;
              break;
            }
            j += m;
          } else {
            ++j;
          }
        }
        if (close != std::string_view::npos && close > i + n) {
          for (size_t p = i + n; p < close;) {
            size_t len = 1;
            const uint32_t cp = decode(s, p, &len);
            lit(p, len, cp, kCode);
            p += len;
          }
          i = close + n;
          continue;
        }
        for (size_t k = 0; k < n; ++k) lit(i + k, 1, '`');
        i += n;
        continue;
      }
      if (c == '[') {
        if (size_t end = link(i, e)) {
          i = end;
          continue;
        }
      }
      if (c == 'h') {
        if (size_t end = autolink(i, e)) {
          i = end;
          continue;
        }
      }
      if (c == '*' || c == '~' || c == '=') {
        size_t n = 0;
        while (i + n < e && s[i + n] == c) ++n;
        if (c != '*' && n < 2) {
          lit(i, 1, static_cast<unsigned char>(c));
          i += 1;
          continue;
        }
        Node d;
        d.delim = true;
        d.ch = c;
        d.s0 = base + static_cast<uint32_t>(i);
        d.n = d.rem = static_cast<int>(n);
        const bool forceOpen = i > b && sepBefore(s, i);
        const bool forceClose = !forceOpen && sepCAt(s.substr(0, e), i + n);
        d.canOpen = !forceClose && i + n < e && (forceOpen || (!isSpaceByte(s[i + n]) && !anySepAt(s.substr(0, e), i + n)));
        d.canClose = !forceOpen && i > b && (forceClose || (!isSpaceByte(s[i - 1]) && !sepBefore(s, i) && !sepCBefore(s, i)));
        size_t after = i + n;
        if (c == '=' && d.canOpen && after < e && s[after] == '{') {
          size_t k = s.find('}', after);
          if (k != std::string_view::npos && k < e) {
            const Hl h = hlFromName(s.substr(after + 1, k - after - 1));
            if (h != Hl::None) {
              d.hl = h;
              d.hlS0 = base + static_cast<uint32_t>(after);
              d.hlS1 = base + static_cast<uint32_t>(k + 1);
              after = k + 1;
              d.canOpen = after < e && (forceOpen || (!isSpaceByte(s[after]) && !anySepAt(s.substr(0, e), after)));
              if (!d.canOpen) {  // "=={green} x": no colour
                d.hl = Hl::None;
                d.hlS0 = d.hlS1 = 0;
                after = i + n;
              }
            }
          }
        }
        nodes.push_back(d);
        i = after;
        continue;
      }
      size_t len = 1;
      const uint32_t cp = decode(s, i, &len);
      lit(i, len, cp);
      i += len;
    }
  }

  void emphasis() {
    for (size_t ci = 0; ci < nodes.size(); ++ci) {
      if (!nodes[ci].delim || !nodes[ci].canClose || !nodes[ci].active) continue;
      while (nodes[ci].rem > 0) {
        Node& c = nodes[ci];
        int oi = -1;
        for (int k = static_cast<int>(ci) - 1; k >= 0; --k) {
          const Node& o = nodes[static_cast<size_t>(k)];
          if (!o.delim || !o.active || !o.canOpen || o.rem <= 0 || o.ch != c.ch) continue;
          if (c.ch != '*' && (o.rem < 2 || c.rem < 2)) continue;
          if (c.ch == '*' && (o.canClose || c.canOpen) && (o.n + c.n) % 3 == 0 && !(o.n % 3 == 0 && c.n % 3 == 0)) continue;
          oi = k;
          break;
        }
        if (oi < 0) break;
        Node& o = nodes[static_cast<size_t>(oi)];
        const int use = c.ch == '*' ? (o.rem >= 2 && c.rem >= 2 ? 2 : 1) : 2;
        const uint8_t m = c.ch == '*' ? (use == 2 ? kBold : kItalic) : c.ch == '~' ? kStrike : kHighlight;
        const Hl hl = o.hl == Hl::None ? Hl::Amber : o.hl;
        const bool colourHere = m == kHighlight && o.hl != Hl::None && !o.hlUsed && o.usedR == 0;
        for (size_t k = static_cast<size_t>(oi) + 1; k < ci; ++k) {
          Node& x = nodes[k];
          x.marks |= m;
          if (m == kHighlight && x.mhl == Hl::None) x.mhl = colourHere ? hl : Hl::Amber;
          if (x.delim) x.active = false;
        }
        if (colourHere) o.hlUsed = true;
        o.rem -= use;
        o.usedR += use;
        c.rem -= use;
        c.usedL += use;
        if (o.rem == 0) o.active = false;
      }
      Node& c = nodes[ci];
      if (c.rem == 0 || !c.canOpen) c.active = false;
    }
  }

  void emit(std::vector<Cell>& out) {
    for (Node& nd : nodes) {
      if (!nd.delim) {
        for (Cell c : nd.cells) {
          c.marks |= nd.marks;
          if (nd.marks & kHighlight) c.hl = nd.mhl == Hl::None ? Hl::Amber : nd.mhl;
          out.push_back(c);
        }
        continue;
      }
      // leftover delimiter characters stay as text
      const uint32_t a = nd.s0 + static_cast<uint32_t>(nd.usedL), z = nd.s0 + static_cast<uint32_t>(nd.n - nd.usedR);
      for (uint32_t p = a; p < z; ++p) {
        Cell c;
        c.s0 = p;
        c.s1 = p + 1;
        c.cp = static_cast<unsigned char>(nd.ch);
        c.marks = nd.marks;
        if (nd.marks & kHighlight) c.hl = nd.mhl == Hl::None ? Hl::Amber : nd.mhl;
        out.push_back(c);
      }
      if (nd.hlS1 > nd.hlS0 && !nd.hlUsed) {
        for (uint32_t p = nd.hlS0; p < nd.hlS1; ++p) {
          Cell c;
          c.s0 = p;
          c.s1 = p + 1;
          c.cp = static_cast<unsigned char>(s[p - base]);
          c.marks = nd.marks;
          if (nd.marks & kHighlight) c.hl = nd.mhl == Hl::None ? Hl::Amber : nd.mhl;
          out.push_back(c);
        }
      }
    }
  }
};

void parseLine(std::string_view src, uint32_t s0, uint32_t s1, Line& L, std::vector<Ref>& refs) {
  L.s0 = s0;
  L.s1 = s1;
  std::string_view ln = src.substr(s0, s1 - s0);
  size_t n = 0;
  while (n < ln.size() && ln[n] == ' ') ++n;
  size_t p = n;
  Kind k = Kind::Para;
  bool checked = false;
  int number = 0;
  auto at = [&](size_t q, std::string_view t) { return ln.size() >= q + t.size() && ln.compare(q, t.size(), t) == 0; };
  auto task = [&](size_t q, size_t* len) -> int {  // 0 none, 1 open, 2 ticked
    if (at(q, "[ ] ")) return *len = 4, 1;
    if (at(q, "[x] ") || at(q, "[X] ")) return *len = 4, 2;
    if (at(q, "[] ")) return *len = 3, 1;
    // a task with nothing after it yet
    if (q + 3 == ln.size() && (at(q, "[ ]") || at(q, "[x]") || at(q, "[X]"))) return *len = 3, at(q, "[ ]") ? 1 : 2;
    return 0;
  };
  size_t tl = 0;
  if (n == 0 && ln == "---") {
    k = Kind::Divider;
    p = ln.size();
  } else if (n == 0 && at(0, "# ")) {
    k = Kind::H1;
    p = 2;
  } else if (n == 0 && at(0, "## ")) {
    k = Kind::H2;
    p = 3;
  } else if (at(n, "- ") || at(n, "* ")) {
    k = Kind::Bullet;
    p = n + 2;
    if (int t = task(p, &tl)) {
      k = Kind::Task;
      checked = t == 2;
      p += tl;
    }
  } else if (int t = task(n, &tl)) {
    k = Kind::Task;
    checked = t == 2;
    p = n + tl;
  } else {
    size_t d = n;
    while (d < ln.size() && d - n < 3 && isDigit(ln[d])) ++d;
    if (d > n && at(d, ". ")) {
      k = Kind::Number;
      number = std::atoi(std::string(ln.substr(n, d - n)).c_str());
      p = d + 2;
    }
  }
  if (k == Kind::Para) p = 0;
  L.kind = k;
  L.checked = checked;
  L.number = number;
  L.indent = static_cast<uint8_t>(k == Kind::Bullet || k == Kind::Number || k == Kind::Task ? std::min<size_t>(n / 2, 3) : 0);
  L.b0 = s0 + static_cast<uint32_t>(p);
  L.cells.clear();
  if (k == Kind::Divider) return;
  Inline in{src.substr(L.b0, s1 - L.b0), L.b0, {}, &refs};
  in.tokenize(0, s1 - L.b0);
  in.emphasis();
  in.emit(L.cells);
  if (k == Kind::Para && !L.cells.empty() && src[L.b0] == '`' && src[s1 - 1] == '`') {
    bool all = true;
    for (const Cell& c : L.cells) all = all && (c.marks & kCode);
    // one span: the cells are contiguous in the source
    for (size_t i = 1; all && i < L.cells.size(); ++i) all = L.cells[i].s0 == L.cells[i - 1].s1;
    if (all) L.kind = Kind::CodeLine;
  }
}

}  // namespace

Doc parse(std::string_view src) {
  Doc d;
  uint32_t a = 0;
  while (true) {
    size_t nl = src.find('\n', a);
    const uint32_t b = nl == std::string_view::npos ? static_cast<uint32_t>(src.size()) : static_cast<uint32_t>(nl);
    d.lines.emplace_back();
    parseLine(src, a, b, d.lines.back(), d.refs);
    if (nl == std::string_view::npos) break;
    a = b + 1;
  }
  return d;
}

// ===================================================================== rich lines and serialization

static std::string cellText(const Doc& d, const Cell& c) {
  if (c.cp == 0 && c.ref >= 0) return d.refs[static_cast<size_t>(c.ref)].label;
  return utf8(c.cp);
}

RLine richLine(std::string_view, const Doc& d, int line) {
  RLine r;
  const Line& L = d.lines[static_cast<size_t>(line)];
  r.kind = L.kind;
  r.indent = L.indent;
  r.checked = L.checked;
  r.number = L.number > 0 ? L.number : 1;
  for (const Cell& c : L.cells) {
    RCell rc;
    rc.text = cellText(d, c);
    rc.marks = c.marks;
    rc.hl = c.hl;
    rc.ref = c.ref;
    if (r.kind == Kind::CodeLine) rc.marks = static_cast<uint8_t>(rc.marks & ~kCode);
    r.cells.push_back(rc);
  }
  return r;
}

namespace {

// Whitespace at the edges of a mark run carries no mark (an opener can't be followed by a space);
// a link's characters share the first one's marks; code lines carry no inline code mark.
RLine normalize(RLine l, const std::vector<Ref>& refs) {
  auto& c = l.cells;
  for (auto& x : c) {
    if (x.ref >= 0) x.marks = static_cast<uint8_t>(x.marks & ~kCode);  // a reference is never code
    if ((x.marks & kHighlight) && x.hl == Hl::None) x.hl = Hl::Amber;
  }
  for (size_t i = 0; i < c.size(); ++i)
    if (c[i].ref >= 0 && i > 0 && c[i - 1].ref == c[i].ref && !refs[static_cast<size_t>(c[i].ref)].atomic) {
      c[i].marks = c[i - 1].marks;
      c[i].hl = c[i - 1].hl;
    }
  for (uint8_t m : {kBold, kItalic, kStrike, kHighlight, kCode}) {
    size_t i = 0;
    while (i < c.size()) {
      if (!(c[i].marks & m)) {
        ++i;
        continue;
      }
      size_t j = i;
      while (j < c.size() && (c[j].marks & m) && (m != kHighlight || c[j].hl == c[i].hl)) ++j;
      auto sp = [&](size_t k) { return c[k].ref < 0 && c[k].text.size() == 1 && isSpaceByte(c[k].text[0]); };
      size_t a = i, z = j;
      if (m == kBold || m == kItalic) {  // invisible on a space; strike and highlight show, so they stay
        while (a < z && sp(a)) ++a;
        while (z > a && sp(z - 1)) --z;
      }
      for (size_t k = i; k < j; ++k)
        if (k < a || k >= z) {
          c[k].marks = static_cast<uint8_t>(c[k].marks & ~m);
          if (m == kHighlight) c[k].hl = Hl::None;
        }
      i = j;
    }
  }
  for (size_t i = 0; i < c.size();) {  // a code run can't start or end with a backtick
    if (!(c[i].marks & kCode)) {
      ++i;
      continue;
    }
    size_t j = i;
    while (j < c.size() && (c[j].marks & kCode) && c[j].marks == c[i].marks && c[j].hl == c[i].hl && c[j].ref < 0) ++j;
    size_t a = i, z = j;
    bool stripped = false;
    while (a < z && c[a].text == "`") c[a++].marks &= static_cast<uint8_t>(~kCode), stripped = true;
    while (z > a && c[z - 1].text == "`") c[--z].marks &= static_cast<uint8_t>(~kCode), stripped = true;
    if (!stripped) i = j;  // else look at the shortened run again
  }
  for (auto& x : c)
    if (!(x.marks & kHighlight)) x.hl = Hl::None;
  if (l.kind == Kind::Divider) c.clear();
  if (l.kind == Kind::H1 || l.kind == Kind::H2 || l.kind == Kind::Para || l.kind == Kind::Divider || l.kind == Kind::CodeLine) l.indent = 0;
  if (l.kind != Kind::Task) l.checked = false;
  if (l.kind == Kind::CodeLine) {
    for (auto& x : c) x.marks = 0, x.hl = Hl::None;
    bool refs = false;
    for (auto& x : c) refs = refs || x.ref >= 0;
    if (c.empty() || refs || c.front().text == "`" || c.back().text == "`") l.kind = Kind::Para;
  }
  l.indent = std::clamp(l.indent, 0, 3);
  if (l.number < 1) l.number = 1;
  return l;
}

std::string prefixOf(const RLine& l) {
  std::string p;
  if (l.kind == Kind::Bullet || l.kind == Kind::Number || l.kind == Kind::Task) p.append(static_cast<size_t>(l.indent) * 2, ' ');
  switch (l.kind) {
    case Kind::H1: p += "# "; break;
    case Kind::H2: p += "## "; break;
    case Kind::Bullet: p += "- "; break;
    case Kind::Number: p += std::to_string(std::min(l.number, 999)) + ". "; break;
    case Kind::Task: p += l.checked ? "[x] " : "[ ] "; break;
    default: break;
  }
  return p;
}

const char* delimOf(uint8_t m) { return m == kBold ? "**" : m == kItalic ? "*" : m == kStrike ? "~~" : "=="; }

// mode 0: minimal escapes; 1: every ASCII punctuation escaped; 2: as 1, every mark change closes
// all marks and reopens them between separators (exact for any marks); 3: as 1 without marks
// (only reached if 2 failed, which the fuzz tests say does not happen).
std::string build(const RLine& l, const std::vector<Ref>& refs, int mode) {
  const bool flat = mode == 2, plain = mode == 3;
  if (l.kind == Kind::Divider) return "---";
  std::string out = prefixOf(l);
  const auto& c = l.cells;
  if (l.kind == Kind::CodeLine) {
    std::string body;
    for (const auto& x : c) body += x.text;
    size_t run = 0, best = 0;
    for (char ch : body) run = ch == '`' ? run + 1 : 0, best = std::max(best, run);
    const std::string fence(best + 1, '`');
    return out + fence + body + fence;
  }
  std::vector<uint8_t> open;  // mark bits in the order opened
  Hl openHl = Hl::None;
  bool closedHere = false;  // a closing run was just written (an opener of the same character needs a separator)
  auto put = [&](const char* dl, bool opening) {
    if (flat && opening) out += kSep;
    else if (opening && closedHere && !out.empty() && out.back() == dl[0]) out += kSep;
    out += dl;
    if (flat && !opening) out += kSepC;
    if (opening) closedHere = false;
  };
  auto closeTo = [&](size_t keep) {
    while (open.size() > keep) {
      put(delimOf(open.back()), false);
      open.pop_back();
      closedHere = true;
    }
  };
  auto runLen = [&](size_t from, uint8_t m) {
    size_t j = from;
    while (j < c.size() && (c[j].marks & m) && (m != kHighlight || c[j].hl == c[from].hl)) ++j;
    return j - from;
  };
  bool atStart = true;
  size_t i = 0;
  while (i < c.size()) {
    const RCell& x = c[i];
    const uint8_t want = plain ? 0 : static_cast<uint8_t>(x.marks & (kBold | kItalic | kStrike | kHighlight));
    // close what is no longer wanted (and what sits above it)
    size_t keep = open.size();
    for (size_t k = 0; k < open.size(); ++k)
      if (!(want & open[k]) || (open[k] == kHighlight && x.hl != openHl)) {
        keep = k;
        break;
      }
    if (flat) {  // any change: close everything, reopen what is wanted
      uint8_t have = 0;
      for (uint8_t m : open) have |= m;
      if (have != want || ((want & kHighlight) && x.hl != openHl)) keep = 0;
    }
    closedHere = false;
    closeTo(keep);
    std::vector<uint8_t> toOpen;
    for (uint8_t m : {kHighlight, kBold, kItalic, kStrike})
      if ((want & m) && std::find(open.begin(), open.end(), m) == open.end()) toOpen.push_back(m);
    // the mark that lasts longest opens first (outermost), so fewer marks close and reopen
    std::stable_sort(toOpen.begin(), toOpen.end(), [&](uint8_t p, uint8_t q) { return runLen(i, p) > runLen(i, q); });
    for (uint8_t m : toOpen) {
      put(delimOf(m), true);
      if (m == kHighlight) {
        openHl = x.hl;
        if (x.hl != Hl::Amber && x.hl != Hl::None) out += std::string("{") + hlName(x.hl) + "}";
      }
      open.push_back(m);
    }
    closedHere = false;
    if (x.ref >= 0) {  // a reference: atomic chip or link text
      const Ref& r = refs[static_cast<size_t>(x.ref)];
      size_t j = i + 1;
      if (!r.atomic)
        while (j < c.size() && c[j].ref == x.ref) ++j;
      std::string label;
      for (size_t k = i; k < j; ++k) label += c[k].text;
      if (!r.atomic && label == r.target && (out.empty() || isSpaceByte(out.back()) || atStart) &&
          (j >= c.size() || (c[j].text.size() == 1 && isSpaceByte(c[j].text[0])))) {
        out += r.target;
      } else {
        Ref w = r;
        w.label = label;
        out += refMarkup(w);
      }
      atStart = false;
      i = j;
      continue;
    }
    if ((x.marks & kCode) && !plain) {
      size_t j = i;
      std::string body;
      while (j < c.size() && (c[j].marks & kCode) && c[j].ref < 0 && c[j].marks == x.marks && c[j].hl == x.hl) body += c[j++].text;
      size_t run = 0, best = 0;
      for (char ch : body) run = ch == '`' ? run + 1 : 0, best = std::max(best, run);
      const std::string fence(best + 1, '`');
      // a code span after a backtick, or a paragraph that would be all code (it would read as a code line)
      if ((!out.empty() && out.back() == '`') || (atStart && l.kind == Kind::Para && j >= c.size() && open.empty())) out += kSep;
      out += fence + body + fence;
      atStart = false;
      i = j;
      continue;
    }
    // plain character
    const std::string& t = x.text;
    if (t.size() == 1 && isPunct(t[0])) {
      const char ch = t[0];
      bool esc = mode >= 1 || ch == '`' || ch == '\\' || ch == '*';
      if (!esc && (ch == '~' || ch == '=')) {
        const bool prevSame = !out.empty() && out.back() == ch;
        const bool nextSame = i + 1 < c.size() && c[i + 1].text.size() == 1 && c[i + 1].text[0] == ch;
        esc = prevSame || nextSame;
      }
      if (!esc && ch == '[') esc = true;
      if (!esc && atStart && l.kind == Kind::Para && (ch == '#' || ch == '-' || ch == '[')) esc = true;
      if (esc) out += '\\';
      out += ch;
    } else {
      if (t == kSep || t == kSepC) out += '\\';  // a literal separator character
      out += t;
    }
    // a para that starts like a numbered item: escape the dot ("1\. ")
    if (atStart && l.kind == Kind::Para) {
      atStart = !(t.size() == 1 && isSpaceByte(t[0])) ? false : atStart;
    }
    ++i;
  }
  closeTo(0);
  if (l.kind == Kind::Para) {  // "12. x" written as a para must not read as a numbered item
    size_t d = 0;
    while (d < out.size() && out[d] == ' ') ++d;
    size_t e = d;
    while (e < out.size() && isDigit(out[e])) ++e;
    if (e > d && e - d <= 3 && e + 1 < out.size() && out[e] == '.' && out[e + 1] == ' ') out.insert(e, "\\");
    if (out == "---") out = "\\---";
  }
  return out;
}

bool cellsEqual(const Doc& d, const Line& L, const RLine& want, const std::vector<Ref>& wantRefs) {
  if (L.kind != want.kind) return false;
  if (want.kind == Kind::Bullet || want.kind == Kind::Number || want.kind == Kind::Task) {
    if (L.indent != want.indent) return false;
  }
  if (want.kind == Kind::Task && L.checked != want.checked) return false;
  if (L.cells.size() != want.cells.size()) return false;
  for (size_t i = 0; i < L.cells.size(); ++i) {
    const Cell& c = L.cells[i];
    const RCell& w = want.cells[i];
    uint8_t cm = c.marks;
    if (want.kind == Kind::CodeLine) cm = static_cast<uint8_t>(cm & ~kCode);
    if (cm != w.marks) return false;
    if ((cm & kHighlight) && c.hl != w.hl) return false;
    if ((c.ref >= 0) != (w.ref >= 0)) return false;
    if (c.ref >= 0) {
      const Ref& a = d.refs[static_cast<size_t>(c.ref)];
      const Ref& b = wantRefs[static_cast<size_t>(w.ref)];
      if (a.target != b.target || a.atomic != b.atomic) return false;
      if (a.atomic && a.label != b.label) return false;
    }
    if (cellText(d, c) != w.text) return false;
  }
  return true;
}

}  // namespace

bool lineMatches(const Doc& d, int line, const RLine& want, const std::vector<Ref>& wantRefs) {
  if (line < 0 || line >= static_cast<int>(d.lines.size())) return false;
  return cellsEqual(d, d.lines[static_cast<size_t>(line)], normalize(want, wantRefs), wantRefs);
}

std::string serializeLine(const RLine& l0, const std::vector<Ref>& refs) {
  const RLine l = normalize(l0, refs);
  for (int mode = 0; mode < 4; ++mode) {
    std::string s = build(l, refs, mode);
    if (mode == 3) return s;
    const Doc d = parse(s);
    if (d.lines.size() == 1 && cellsEqual(d, d.lines[0], l, refs)) return s;
  }
  return {};
}

// ===================================================================== positions

Pos clampPos(const Doc& d, Pos p) {
  p.line = gl::clampSafe(p.line, 0, static_cast<int>(d.lines.size()) - 1);
  p.cell = gl::clampSafe(p.cell, 0, static_cast<int>(d.lines[static_cast<size_t>(p.line)].cells.size()));
  return p;
}

uint32_t srcOf(const Doc& d, Pos p) {
  p = clampPos(d, p);
  const Line& L = d.lines[static_cast<size_t>(p.line)];
  if (L.kind == Kind::Divider) return L.s1;
  if (p.cell == 0) return L.cells.empty() ? (L.kind == Kind::CodeLine ? L.b0 + 1 : std::max(L.b0, std::min(L.s1, L.b0))) : L.cells[0].s0;
  return L.cells[static_cast<size_t>(p.cell - 1)].s1;
}

// Right affinity: the start of the cell at p (or the left-affinity point at a line end).
static uint32_t srcRight(const Doc& d, Pos p) {
  p = clampPos(d, p);
  const Line& L = d.lines[static_cast<size_t>(p.line)];
  if (p.cell < static_cast<int>(L.cells.size())) return L.cells[static_cast<size_t>(p.cell)].s0;
  return srcOf(d, p);
}

Pos posOfSrc(const Doc& d, uint32_t off) {
  int li = 0;
  for (size_t i = 0; i < d.lines.size(); ++i)
    if (d.lines[i].s0 <= off) li = static_cast<int>(i);
  const Line& L = d.lines[static_cast<size_t>(li)];
  int best = 0;
  for (int k = 0; k <= static_cast<int>(L.cells.size()); ++k)
    if (srcOf(d, Pos{li, k}) <= off) best = k;
  return Pos{li, best};
}

// ===================================================================== edits

namespace {

std::string replaceRange(std::string_view src, uint32_t a, uint32_t b, std::string_view with) {
  std::string o;
  o.reserve(src.size() + with.size());
  o.append(src.substr(0, a));
  o.append(with);
  o.append(src.substr(b));
  return o;
}

// Replaces lines [l0, l1] of src: the candidate text if it parses to `want`, else the serialized lines.
std::string applyLines(std::string_view src, const Doc& d, int l0, int l1, const std::vector<RLine>& want, const std::vector<Ref>& refs,
                       const std::string* candidate) {
  const uint32_t a = d.lines[static_cast<size_t>(l0)].s0, b = d.lines[static_cast<size_t>(l1)].s1;
  if (candidate) {
    const Doc cd = parse(*candidate);
    bool ok = cd.lines.size() == want.size();
    for (size_t i = 0; ok && i < want.size(); ++i) ok = cellsEqual(cd, cd.lines[i], normalize(want[i], refs), refs);
    if (ok) return replaceRange(src, a, b, *candidate);
  }
  std::string body;
  for (size_t i = 0; i < want.size(); ++i) {
    if (i) body += '\n';
    body += serializeLine(want[i], refs);
  }
  return replaceRange(src, a, b, body);
}

std::vector<RCell> slice(const RLine& l, int a, int b) {
  a = gl::clampSafe(a, 0, static_cast<int>(l.cells.size()));
  b = gl::clampSafe(b, a, static_cast<int>(l.cells.size()));
  return std::vector<RCell>(l.cells.begin() + a, l.cells.begin() + b);
}

std::string lineSrc(std::string_view src, const Line& L) { return std::string(src.substr(L.s0, L.s1 - L.s0)); }

}  // namespace

Edit insertText(std::string_view src, Pos at, std::string_view text) {
  const Doc d = parse(src);
  at = clampPos(d, at);
  const uint32_t off = srcOf(d, at);
  Edit e;
  e.src = replaceRange(src, off, off, text);
  const Doc nd = parse(e.src);
  e.caret = posOfSrc(nd, off + static_cast<uint32_t>(text.size()));
  return e;
}

Edit newline(std::string_view src, Pos at) {
  const Doc d = parse(src);
  at = clampPos(d, at);
  const Line& L = d.lines[static_cast<size_t>(at.line)];
  const bool list = L.kind == Kind::Bullet || L.kind == Kind::Number || L.kind == Kind::Task;
  Edit e;
  if (list && L.cells.empty()) {  // an empty item ends the list
    e.src = replaceRange(src, L.s0, L.s1, "");
    e.caret = Pos{at.line, 0};
    return e;
  }
  RLine cur = richLine(src, d, at.line);
  RLine a = cur, b = cur;
  a.cells = slice(cur, 0, at.cell);
  b.cells = slice(cur, at.cell, static_cast<int>(cur.cells.size()));
  if (cur.kind == Kind::H1 || cur.kind == Kind::H2 || cur.kind == Kind::Divider) {
    b.kind = Kind::Para;
    if (at.cell == 0 && !cur.cells.empty()) {  // Enter at a heading's start: an empty line above it
      a = cur;
      a.kind = Kind::Para;
      a.cells.clear();
      b = cur;
    }
  }
  if (cur.kind == Kind::Number) b.number = cur.number + 1;
  if (cur.kind == Kind::Task) b.checked = false;
  // direct candidate: split the source, the new line taking the list prefix
  std::string pre;
  if (list) {
    pre = std::string(src.substr(L.s0, L.b0 - L.s0));
    if (cur.kind == Kind::Number) pre = std::string(static_cast<size_t>(cur.indent) * 2, ' ') + std::to_string(cur.number + 1) + ". ";
    if (cur.kind == Kind::Task) {
      const size_t q = pre.find('[');
      if (q != std::string::npos) pre = pre.substr(0, q) + "[ ] ";
    }
  }
  const uint32_t off = srcOf(d, at);
  std::string cand = lineSrc(src, L);
  cand.insert(off - L.s0, "\n" + pre);
  std::vector<RLine> want{a, b};
  if ((cur.kind == Kind::H1 || cur.kind == Kind::H2) && at.cell == 0 && !cur.cells.empty()) {
    cand = "\n" + lineSrc(src, L);
  }
  e.src = applyLines(src, d, at.line, at.line, want, d.refs, &cand);
  e.caret = Pos{at.line + 1, 0};
  if ((cur.kind == Kind::H1 || cur.kind == Kind::H2) && at.cell == 0 && !cur.cells.empty()) e.caret = Pos{at.line + 1, 0};
  return e;
}

Edit erase(std::string_view src, Pos a, Pos b) {
  const Doc d = parse(src);
  a = clampPos(d, a);
  b = clampPos(d, b);
  if (b < a) std::swap(a, b);
  Edit e;
  e.caret = a;
  if (a == b) {
    e.src = std::string(src);
    return e;
  }
  const Line& LA = d.lines[static_cast<size_t>(a.line)];
  const Line& LB = d.lines[static_cast<size_t>(b.line)];
  RLine ra = richLine(src, d, a.line), rb = richLine(src, d, b.line);
  RLine w = ra;
  w.cells = slice(ra, 0, a.cell);
  auto tail = slice(rb, b.cell, static_cast<int>(rb.cells.size()));
  w.cells.insert(w.cells.end(), tail.begin(), tail.end());
  if (a.line != b.line && a.cell == 0 && LA.cells.empty() && LA.kind == Kind::Para) {  // joining onto an empty line: keep the lower line's kind
    w = rb;
    w.cells = tail;
  }
  std::string cand;
  if (a.line == b.line) {  // remove exactly the cells' own bytes (delimiters stay)
    cand = lineSrc(src, LA);
    for (int k = b.cell - 1; k >= a.cell; --k) {
      const Cell& c = LA.cells[static_cast<size_t>(k)];
      cand.erase(c.s0 - LA.s0, c.s1 - c.s0);
    }
    const Doc cd = parse(cand);
    if (!(cd.lines.size() == 1 && cellsEqual(cd, cd.lines[0], normalize(w, d.refs), d.refs))) cand = lineSrc(src, LA);  // fall through below
    else {
      e.src = replaceRange(src, LA.s0, LA.s1, cand);
      return e;
    }
    // second try: cut from the left point to the right point
    cand = std::string(src.substr(LA.s0, srcOf(d, a) - LA.s0)) + std::string(src.substr(srcRight(d, b), LA.s1 - srcRight(d, b)));
  } else {
    if (w.kind == rb.kind && a.cell == 0 && LA.cells.empty() && LA.kind == Kind::Para)
      cand = std::string(src.substr(LB.s0, LB.s1 - LB.s0));
    else
      cand = std::string(src.substr(LA.s0, srcOf(d, a) - LA.s0)) + std::string(src.substr(srcRight(d, b), LB.s1 - srcRight(d, b)));
  }
  e.src = applyLines(src, d, a.line, b.line, {w}, d.refs, &cand);
  return e;
}

Edit backspace(std::string_view src, Pos at, bool literal) {
  const Doc d = parse(src);
  at = clampPos(d, at);
  const Line& L = d.lines[static_cast<size_t>(at.line)];
  if (at.cell > 0) return erase(src, Pos{at.line, at.cell - 1}, at);
  Edit e;
  e.caret = at;
  if (L.kind == Kind::Divider) {  // remove the rule
    if (at.line > 0) {
      const Line& P = d.lines[static_cast<size_t>(at.line - 1)];
      e.src = replaceRange(src, P.s1, L.s1, "");
      e.caret = Pos{at.line - 1, static_cast<int>(P.cells.size())};
    } else {
      e.src = replaceRange(src, L.s0, L.s1, "");
    }
    return e;
  }
  if (L.kind != Kind::Para) {
    if (L.indent > 0) return indent(src, at.line, at.line, -1);
    std::string pre;
    if (literal) {  // keep what was typed, as text: "\- ", "\# ", "\[ ] ", "1\. "
      pre = std::string(src.substr(L.s0, L.b0 - L.s0));
      size_t q = 0;
      while (q < pre.size() && pre[q] == ' ') ++q;
      if (L.kind == Kind::Number) {
        size_t dot = pre.find('.');
        if (dot != std::string::npos) pre.insert(dot, "\\");
      } else if (q < pre.size()) {
        pre.insert(q, "\\");
      }
    }
    RLine w = richLine(src, d, at.line);
    std::string cand = pre + std::string(src.substr(L.b0, L.s1 - L.b0));
    if (literal) {
      // the prefix characters become text cells
      RLine lit;
      lit.kind = Kind::Para;
      const Doc pd = parse(pre);
      RLine pl = richLine(pre, pd, 0);
      lit.cells = pl.cells;
      lit.cells.insert(lit.cells.end(), w.cells.begin(), w.cells.end());
      w = lit;
      e.caret = Pos{at.line, static_cast<int>(pl.cells.size())};
    } else {
      w.kind = Kind::Para;
    }
    w.kind = Kind::Para;
    e.src = applyLines(src, d, at.line, at.line, {w}, d.refs, &cand);
    return e;
  }
  if (at.line == 0) {
    e.src = std::string(src);
    return e;
  }
  const Line& P = d.lines[static_cast<size_t>(at.line - 1)];
  const Pos pe{at.line - 1, static_cast<int>(P.cells.size())};
  if (P.kind == Kind::Divider) {
    e.src = replaceRange(src, P.s0, L.s0, "");
    e.caret = Pos{at.line - 1, 0};
    return e;
  }
  e = erase(src, pe, at);
  e.caret = pe;
  return e;
}

Edit deleteForward(std::string_view src, Pos at) {
  const Doc d = parse(src);
  at = clampPos(d, at);
  const Line& L = d.lines[static_cast<size_t>(at.line)];
  if (at.cell < static_cast<int>(L.cells.size())) return erase(src, at, Pos{at.line, at.cell + 1});
  if (at.line + 1 < static_cast<int>(d.lines.size())) {
    const Line& N = d.lines[static_cast<size_t>(at.line + 1)];
    if (N.kind == Kind::Divider) {
      Edit e;
      e.src = replaceRange(src, L.s1, N.s1, "");
      e.caret = at;
      return e;
    }
    if (L.kind == Kind::Divider) {
      Edit e;
      e.src = replaceRange(src, L.s0, N.s0, "");
      e.caret = Pos{at.line, 0};
      return e;
    }
    return erase(src, at, Pos{at.line + 1, 0});
  }
  Edit e;
  e.src = std::string(src);
  e.caret = at;
  return e;
}

namespace {
template <class F>
std::string forCells(std::string_view src, Pos a, Pos b, F f) {
  const Doc d = parse(src);
  a = clampPos(d, a);
  b = clampPos(d, b);
  if (b < a) std::swap(a, b);
  std::string out(src);
  for (int li = b.line; li >= a.line; --li) {  // from the end: offsets before stay valid
    const Line& L = d.lines[static_cast<size_t>(li)];
    const int c0 = li == a.line ? a.cell : 0, c1 = li == b.line ? b.cell : static_cast<int>(L.cells.size());
    if (c1 <= c0) continue;
    RLine r = richLine(src, d, li);
    bool changed = false;
    for (int k = c0; k < c1; ++k) changed |= f(r.cells[static_cast<size_t>(k)]);
    if (!changed) continue;
    const std::string s = serializeLine(r, d.refs);
    out = replaceRange(out, L.s0, L.s1, s);
  }
  return out;
}
}  // namespace

std::string setMark(std::string_view src, Pos a, Pos b, uint8_t mark, bool on) {
  return forCells(src, a, b, [&](RCell& c) {
    const uint8_t m = on ? static_cast<uint8_t>(c.marks | mark) : static_cast<uint8_t>(c.marks & ~mark);
    const bool ch = m != c.marks;
    c.marks = m;
    return ch;
  });
}

std::string setHighlight(std::string_view src, Pos a, Pos b, Hl h) {
  return forCells(src, a, b, [&](RCell& c) {
    const uint8_t m = h == Hl::None ? static_cast<uint8_t>(c.marks & ~kHighlight) : static_cast<uint8_t>(c.marks | kHighlight);
    const bool ch = m != c.marks || c.hl != h;
    c.marks = m;
    c.hl = h;
    return ch;
  });
}

std::string clearFormatting(std::string_view src, Pos a, Pos b) {
  return forCells(src, a, b, [&](RCell& c) {
    const bool ch = c.marks != 0 || c.hl != Hl::None;
    c.marks = 0;
    c.hl = Hl::None;
    return ch;
  });
}

bool hasMark(const Doc& d, Pos a, Pos b, uint8_t mark) {
  a = clampPos(d, a);
  b = clampPos(d, b);
  if (b < a) std::swap(a, b);
  if (a == b) {
    const Line& L = d.lines[static_cast<size_t>(a.line)];
    if (L.cells.empty()) return false;
    const int k = a.cell > 0 ? a.cell - 1 : 0;
    return (L.cells[static_cast<size_t>(k)].marks & mark) != 0;
  }
  bool any = false;
  for (int li = a.line; li <= b.line; ++li) {
    const Line& L = d.lines[static_cast<size_t>(li)];
    const int c0 = li == a.line ? a.cell : 0, c1 = li == b.line ? b.cell : static_cast<int>(L.cells.size());
    for (int k = c0; k < c1; ++k) {
      if (!(L.cells[static_cast<size_t>(k)].marks & mark)) return false;
      any = true;
    }
  }
  return any;
}

Edit setKind(std::string_view src, int l0, int l1, Kind k) {
  Doc d = parse(src);
  l0 = gl::clampSafe(l0, 0, static_cast<int>(d.lines.size()) - 1);
  l1 = gl::clampSafe(l1, l0, static_cast<int>(d.lines.size()) - 1);
  std::string out(src);
  int num = 1;
  if (k == Kind::Number && l0 > 0 && d.lines[static_cast<size_t>(l0 - 1)].kind == Kind::Number) num = displayNumber(d, l0 - 1) + 1;
  std::vector<std::pair<int, std::string>> repl;
  for (int li = l0; li <= l1; ++li) {
    const Line& L = d.lines[static_cast<size_t>(li)];
    RLine r = richLine(src, d, li);
    const bool keepIndent = (k == Kind::Bullet || k == Kind::Number || k == Kind::Task);
    r.indent = keepIndent ? L.indent : 0;
    if (L.kind == Kind::CodeLine && k != Kind::CodeLine)
      for (auto& c : r.cells) c.marks = 0;
    r.kind = k;
    r.number = num++;
    if (k != Kind::Task) r.checked = false;
    if (k == Kind::Task && L.kind == Kind::Task) r.checked = L.checked;
    std::string cand;
    if (k != Kind::CodeLine && L.kind != Kind::CodeLine && k != Kind::Divider && L.kind != Kind::Divider) {
      RLine pr = r;
      pr.cells.clear();
      cand = prefixOf(pr) + std::string(src.substr(L.b0, L.s1 - L.b0));
    }
    std::string s;
    if (!cand.empty() || (L.cells.empty() && k != Kind::CodeLine)) {
      const Doc cd = parse(cand);
      if (cd.lines.size() == 1 && cellsEqual(cd, cd.lines[0], normalize(r, d.refs), d.refs)) s = cand;
    }
    if (s.empty()) s = serializeLine(r, d.refs);
    repl.push_back({li, s});
  }
  for (auto it = repl.rbegin(); it != repl.rend(); ++it) {
    const Line& L = d.lines[static_cast<size_t>(it->first)];
    out = replaceRange(out, L.s0, L.s1, it->second);
  }
  Edit e;
  e.src = out;
  e.caret = Pos{l1, 0};
  const Doc nd = parse(out);
  e.caret = Pos{l1, static_cast<int>(nd.lines[static_cast<size_t>(std::min<int>(l1, static_cast<int>(nd.lines.size()) - 1))].cells.size())};
  return e;
}

std::string toggleTask(std::string_view src, int line) {
  const Doc d = parse(src);
  if (line < 0 || line >= static_cast<int>(d.lines.size())) return std::string(src);
  const Line& L = d.lines[static_cast<size_t>(line)];
  if (L.kind != Kind::Task) return std::string(src);
  std::string_view pre = src.substr(L.s0, L.b0 - L.s0);
  const size_t q = pre.find('[');
  if (q == std::string_view::npos) return std::string(src);
  const uint32_t at = L.s0 + static_cast<uint32_t>(q);
  if (pre.compare(q, 2, "[]") == 0) return replaceRange(src, at, at + 2, "[x]");
  return replaceRange(src, at + 1, at + 2, L.checked ? " " : "x");
}

Edit indent(std::string_view src, int l0, int l1, int delta) {
  const Doc d = parse(src);
  l0 = gl::clampSafe(l0, 0, static_cast<int>(d.lines.size()) - 1);
  l1 = gl::clampSafe(l1, l0, static_cast<int>(d.lines.size()) - 1);
  std::string out(src);
  for (int li = l1; li >= l0; --li) {
    const Line& L = d.lines[static_cast<size_t>(li)];
    if (L.kind != Kind::Bullet && L.kind != Kind::Number && L.kind != Kind::Task) continue;
    size_t n = 0;
    while (L.s0 + n < L.s1 && src[L.s0 + n] == ' ') ++n;
    const int ni = std::clamp(static_cast<int>(L.indent) + delta, 0, 3);
    out = replaceRange(out, L.s0, L.s0 + static_cast<uint32_t>(n), std::string(static_cast<size_t>(ni) * 2, ' '));
  }
  Edit e;
  e.src = out;
  e.caret = Pos{l1, 0};
  return e;
}

Edit insertRef(std::string_view src, Pos at, const Ref& r) {
  const Doc d = parse(src);
  at = clampPos(d, at);
  const uint32_t off = srcOf(d, at);
  const std::string m = refMarkup(r);
  Edit e;
  e.src = replaceRange(src, off, off, m);
  const Doc nd = parse(e.src);
  e.caret = posOfSrc(nd, off + static_cast<uint32_t>(m.size()));
  return e;
}

Edit moveLines(std::string_view src, int l0, int l1, int delta) {
  const Doc d = parse(src);
  const int n = static_cast<int>(d.lines.size());
  Edit e;
  e.src = std::string(src);
  e.caret = Pos{l0, 0};
  if (l0 < 0 || l1 >= n || l0 > l1 || delta == 0) return e;
  if ((delta < 0 && l0 == 0) || (delta > 0 && l1 == n - 1)) return e;
  std::vector<std::string> lines;
  for (const Line& L : d.lines) lines.push_back(lineSrc(src, L));
  if (delta < 0) {
    std::rotate(lines.begin() + l0 - 1, lines.begin() + l0, lines.begin() + l1 + 1);
    e.caret = Pos{l0 - 1, 0};
  } else {
    std::rotate(lines.begin() + l0, lines.begin() + l1 + 1, lines.begin() + l1 + 2);
    e.caret = Pos{l0 + 1, 0};
  }
  std::string o;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (i) o += '\n';
    o += lines[i];
  }
  e.src = o;
  return e;
}

Edit unlinkRef(std::string_view src, Pos p) {
  const Doc d = parse(src);
  p = clampPos(d, p);
  const Line& L = d.lines[static_cast<size_t>(p.line)];
  Edit e;
  e.src = std::string(src);
  e.caret = p;
  if (p.cell >= static_cast<int>(L.cells.size())) return e;
  const Cell& c = L.cells[static_cast<size_t>(p.cell)];
  if (c.ref < 0 || !d.refs[static_cast<size_t>(c.ref)].atomic) return e;
  std::string lab;
  for (char ch : d.refs[static_cast<size_t>(c.ref)].label) {
    if (isPunct(ch)) lab += '\\';
    lab += ch;
  }
  e.src = replaceRange(src, c.s0, c.s1, lab);
  return e;
}

std::string relabel(std::string_view src, std::string_view target, std::string_view label) {
  const Doc d = parse(src);
  std::string out(src);
  for (auto li = d.lines.rbegin(); li != d.lines.rend(); ++li)
    for (auto c = li->cells.rbegin(); c != li->cells.rend(); ++c) {
      if (c->ref < 0) continue;
      const Ref& r = d.refs[static_cast<size_t>(c->ref)];
      if (!r.atomic || r.target != target || r.label == label) continue;
      Ref w = r;
      w.label = std::string(label);
      out = replaceRange(out, c->s0, c->s1, refMarkup(w));
    }
  return out;
}

std::string copySource(std::string_view src, Pos a, Pos b) {
  const Doc d = parse(src);
  a = clampPos(d, a);
  b = clampPos(d, b);
  if (b < a) std::swap(a, b);
  std::string out;
  for (int li = a.line; li <= b.line; ++li) {
    const Line& L = d.lines[static_cast<size_t>(li)];
    const int c0 = li == a.line ? a.cell : 0, c1 = li == b.line ? b.cell : static_cast<int>(L.cells.size());
    if (li > a.line) out += '\n';
    RLine r = richLine(src, d, li);
    const bool whole = c0 == 0 && c1 == static_cast<int>(L.cells.size()) && (a.line != b.line || (c0 == 0 && c1 > 0) || L.cells.empty());
    if (!whole) {
      r.kind = Kind::Para;
      r.cells = slice(r, c0, c1);
    }
    out += serializeLine(r, d.refs);
  }
  return out;
}

std::string plainLine(const Doc& d, int line) {
  std::string o;
  for (const Cell& c : d.lines[static_cast<size_t>(line)].cells) o += cellText(d, c);
  return o;
}

std::string copyPlain(std::string_view src, Pos a, Pos b) {
  const Doc d = parse(src);
  a = clampPos(d, a);
  b = clampPos(d, b);
  if (b < a) std::swap(a, b);
  std::string out;
  for (int li = a.line; li <= b.line; ++li) {
    const Line& L = d.lines[static_cast<size_t>(li)];
    const int c0 = li == a.line ? a.cell : 0, c1 = li == b.line ? b.cell : static_cast<int>(L.cells.size());
    if (li > a.line) out += '\n';
    if (L.kind == Kind::Divider && c0 == 0) out += "---";
    for (int k = c0; k < c1; ++k) out += cellText(d, L.cells[static_cast<size_t>(k)]);
  }
  return out;
}

int displayNumber(const Doc& d, int line) {
  const Line& L = d.lines[static_cast<size_t>(line)];
  if (L.kind != Kind::Number) return 0;
  int k = line, count = 0, start = L.number;
  while (k >= 0) {
    const Line& P = d.lines[static_cast<size_t>(k)];
    const bool deeper = (P.kind == Kind::Bullet || P.kind == Kind::Number || P.kind == Kind::Task) && P.indent > L.indent;
    if (deeper) {
      --k;
      continue;
    }
    if (P.kind != Kind::Number || P.indent != L.indent) break;
    start = P.number;
    ++count;
    --k;
  }
  return std::max(0, start) + count - 1;
}

std::string pageTitle(std::string_view src) {
  const Doc d = parse(src);
  std::string first;
  for (size_t i = 0; i < d.lines.size(); ++i) {
    const Line& L = d.lines[i];
    std::string t = plainLine(d, static_cast<int>(i));
    while (!t.empty() && isSpaceByte(t.back())) t.pop_back();
    size_t s = 0;
    while (s < t.size() && isSpaceByte(t[s])) ++s;
    t = t.substr(s);
    if (t.empty()) continue;
    if (L.kind == Kind::H1 || L.kind == Kind::H2) return t;
    if (first.empty()) first = t;
  }
  return first;
}

std::vector<Task> tasks(std::string_view src) {
  const Doc d = parse(src);
  std::vector<Task> out;
  for (size_t i = 0; i < d.lines.size(); ++i) {
    const Line& L = d.lines[i];
    if (L.kind != Kind::Task) continue;
    Task t;
    t.line = static_cast<int>(i);
    t.checked = L.checked;
    t.text = std::string(src.substr(L.b0, L.s1 - L.b0));
    out.push_back(t);
  }
  return out;
}

// ---- three-way merge ----
namespace {
std::vector<std::string> splitLines(std::string_view s) {
  std::vector<std::string> v;
  size_t a = 0;
  while (true) {
    size_t b = s.find('\n', a);
    v.emplace_back(s.substr(a, b == std::string_view::npos ? std::string_view::npos : b - a));
    if (b == std::string_view::npos) break;
    a = b + 1;
  }
  return v;
}
// For each base line, the matching line index in `o` (or -1), by longest common subsequence.
std::vector<int> lcsMap(const std::vector<std::string>& base, const std::vector<std::string>& o) {
  const size_t n = base.size(), m = o.size();
  std::vector<int> map(n, -1);
  if (n * m > 4000000) {  // too big: match equal prefix and suffix only
    size_t p = 0;
    while (p < n && p < m && base[p] == o[p]) map[p] = static_cast<int>(p), ++p;
    size_t q = 0;
    while (q < n - p && q < m - p && base[n - 1 - q] == o[m - 1 - q]) map[n - 1 - q] = static_cast<int>(m - 1 - q), ++q;
    return map;
  }
  std::vector<uint32_t> t((n + 1) * (m + 1), 0);
  auto T = [&](size_t i, size_t j) -> uint32_t& { return t[i * (m + 1) + j]; };
  for (size_t i = n; i-- > 0;)
    for (size_t j = m; j-- > 0;) T(i, j) = base[i] == o[j] ? T(i + 1, j + 1) + 1 : std::max(T(i + 1, j), T(i, j + 1));
  size_t i = 0, j = 0;
  while (i < n && j < m) {
    if (base[i] == o[j]) {
      map[i] = static_cast<int>(j);
      ++i;
      ++j;
    } else if (T(i + 1, j) >= T(i, j + 1)) {
      ++i;
    } else {
      ++j;
    }
  }
  return map;
}
}  // namespace

std::string merge3(std::string_view base, std::string_view mine, std::string_view theirs, bool* conflict) {
  if (conflict) *conflict = false;
  if (mine == theirs || base == theirs) return std::string(mine);
  if (base == mine) return std::string(theirs);
  const auto B = splitLines(base), M = splitLines(mine), T = splitLines(theirs);
  const auto bm = lcsMap(B, M), bt = lcsMap(B, T);
  std::vector<std::string> out;
  int pm = 0, pt = 0;  // next unread in M, T
  size_t pb = 0;
  auto flush = [&](size_t b1, int m1, int t1) {  // chunks base[pb..b1), M[pm..m1), T[pt..t1)
    std::vector<std::string> cb(B.begin() + static_cast<long>(pb), B.begin() + static_cast<long>(b1));
    std::vector<std::string> cm(M.begin() + pm, M.begin() + m1), ct(T.begin() + pt, T.begin() + t1);
    if (cm == cb) out.insert(out.end(), ct.begin(), ct.end());
    else if (ct == cb || ct == cm) out.insert(out.end(), cm.begin(), cm.end());
    else {
      out.insert(out.end(), ct.begin(), ct.end());
      out.insert(out.end(), cm.begin(), cm.end());
      if (conflict) *conflict = true;
    }
  };
  for (size_t i = 0; i < B.size(); ++i) {
    if (bm[i] < pm || bt[i] < pt || bm[i] < 0 || bt[i] < 0) continue;
    flush(i, bm[i], bt[i]);
    out.push_back(B[i]);
    pb = i + 1;
    pm = bm[i] + 1;
    pt = bt[i] + 1;
  }
  flush(B.size(), static_cast<int>(M.size()), static_cast<int>(T.size()));
  std::string s;
  for (size_t i = 0; i < out.size(); ++i) {
    if (i) s += '\n';
    s += out[i];
  }
  return s;
}

int wordLeft(const Doc& d, Pos p) {
  p = clampPos(d, p);
  const auto& c = d.lines[static_cast<size_t>(p.line)].cells;
  int k = p.cell;
  while (k > 0 && isSpaceCp(c[static_cast<size_t>(k - 1)].cp) && c[static_cast<size_t>(k - 1)].ref < 0) --k;
  while (k > 0 && !(isSpaceCp(c[static_cast<size_t>(k - 1)].cp) && c[static_cast<size_t>(k - 1)].ref < 0)) {
    --k;
    if (c[static_cast<size_t>(k)].cp == 0) break;  // a chip is one word
  }
  return k;
}
int wordRight(const Doc& d, Pos p) {
  p = clampPos(d, p);
  const auto& c = d.lines[static_cast<size_t>(p.line)].cells;
  const int n = static_cast<int>(c.size());
  int k = p.cell;
  while (k < n && isSpaceCp(c[static_cast<size_t>(k)].cp) && c[static_cast<size_t>(k)].ref < 0) ++k;
  while (k < n && !(isSpaceCp(c[static_cast<size_t>(k)].cp) && c[static_cast<size_t>(k)].ref < 0)) {
    ++k;
    if (c[static_cast<size_t>(k - 1)].cp == 0) break;
  }
  return k;
}

}  // namespace gl::notetext
