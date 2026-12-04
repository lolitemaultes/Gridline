// Gridline - Track Receipt: Tracklib licence details from the song pages (see TracklibLookup.h).
#include "TracklibLookup.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include "Json.h"
#include "Platform.h"
#include "Project.h"

namespace fs = std::filesystem;

namespace gl::receipt::online {

namespace {

// ---- slugs ----------------------------------------------------------------------

// The next code point of UTF-8 text (a broken byte counts as itself, so it is dropped as non-ASCII).
uint32_t nextCode(const std::string& s, size_t& i) {
  const auto b = static_cast<unsigned char>(s[i]);
  int n = b < 0x80 ? 1 : (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 0;
  if (n == 0 || i + static_cast<size_t>(n) > s.size()) {
    ++i;
    return 0xFFFD;
  }
  uint32_t c = n == 1 ? b : n == 2 ? (b & 0x1Fu) : n == 3 ? (b & 0x0Fu) : (b & 0x07u);
  for (int k = 1; k < n; ++k) {
    const auto x = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
    if ((x & 0xC0) != 0x80) {
      ++i;
      return 0xFFFD;
    }
    c = (c << 6) | (x & 0x3Fu);
  }
  i += static_cast<size_t>(n);
  return c;
}

// A letter with an accent that comes apart into a plain letter and its mark (as the store's own
// slugs do): that letter, lower case; 0 for anything else.
char foldAccent(uint32_t c) {
  if (c >= 0xC0 && c <= 0xFF) {
    static const char* t =  // U+00C0 .. U+00FF ('.' = does not come apart)
        "aaaaaa.ceeeeiiii.nooooo..uuuuy.."
        "aaaaaa.ceeeeiiii.nooooo..uuuuy.y";
    const char r = t[c - 0xC0];
    return r == '.' ? 0 : r;
  }
  if (c >= 0x100 && c <= 0x17F) {  // Latin Extended-A
    struct R {
      uint32_t a, b;
      char l;
    };
    static const R ranges[] = {{0x100, 0x105, 'a'}, {0x106, 0x10D, 'c'}, {0x10E, 0x10F, 'd'}, {0x112, 0x11B, 'e'}, {0x11C, 0x123, 'g'},
                               {0x124, 0x125, 'h'}, {0x128, 0x130, 'i'}, {0x134, 0x135, 'j'}, {0x136, 0x137, 'k'}, {0x139, 0x140, 'l'},
                               {0x143, 0x149, 'n'}, {0x14C, 0x151, 'o'}, {0x154, 0x159, 'r'}, {0x15A, 0x161, 's'}, {0x162, 0x165, 't'},
                               {0x168, 0x173, 'u'}, {0x174, 0x175, 'w'}, {0x176, 0x178, 'y'}, {0x179, 0x17E, 'z'}, {0x17F, 0x17F, 's'}};
    for (const R& r : ranges)
      if (c >= r.a && c <= r.b) return r.l;
  }
  return 0;
}

// Letters that do not come apart, written out (a second spelling to try): "ı" -> "i", "ß" -> "ss".
const char* spellOut(uint32_t c) {
  switch (c) {
    case 0xC6: case 0xE6: return "ae";
    case 0xD8: case 0xF8: return "o";
    case 0xDF: return "ss";
    case 0xD0: case 0xF0: case 0x110: case 0x111: return "d";
    case 0xDE: case 0xFE: return "th";
    case 0x126: case 0x127: return "h";
    case 0x131: return "i";
    case 0x132: case 0x133: return "ij";
    case 0x141: case 0x142: return "l";
    case 0x14A: case 0x14B: return "n";
    case 0x152: case 0x153: return "oe";
    case 0x166: case 0x167: return "t";
    default: return nullptr;
  }
}

enum Mode : unsigned {
  kBase = 0,
  kPunctSplits = 1,  // punctuation between words is a separator ("i:gres" -> "i-gres"), not dropped ("igres")
  kSpellOut = 2,     // letters that do not come apart are written out ("hafiz"), not dropped ("hafz")
  kAmpAnd = 4,       // "&" is "and"
};

bool spaceLike(uint32_t c) { return c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || (c >= 0x2010 && c <= 0x2015) || c == 0x2212; }

std::string slugWith(const std::string& text, unsigned mode) {
  std::string out;
  bool sep = false;
  auto letters = [&](const char* t) {
    if (sep && !out.empty()) out += '-';
    sep = false;
    out += t;
  };
  for (size_t i = 0; i < text.size();) {
    const uint32_t c = nextCode(text, i);
    if (c < 0x80) {
      const char ch = static_cast<char>(c);
      if (std::isalnum(static_cast<unsigned char>(ch))) {
        const char low[2] = {static_cast<char>(std::tolower(static_cast<unsigned char>(ch))), 0};
        letters(low);
      } else if (std::isspace(static_cast<unsigned char>(ch)) || ch == '-' || ch == '_') {
        sep = true;
      } else if (ch == '&' && (mode & kAmpAnd)) {
        sep = true;
        letters("and");
        sep = true;
      } else if (mode & kPunctSplits) {
        sep = true;
      }
      continue;
    }
    if (const char f = foldAccent(c)) {
      const char low[2] = {f, 0};
      letters(low);
    } else if (const char* w = (mode & kSpellOut) ? spellOut(c) : nullptr) {
      letters(w);
    } else if (spaceLike(c)) {
      sep = true;
    }
    // (anything else, marks included, is dropped)
  }
  return out;
}

// "pt" <-> "part" as a whole word of a slug; "" when the slug has neither.
std::string swapPart(const std::string& s) {
  std::vector<std::string> w;
  std::stringstream ss(s);
  bool any = false;
  for (std::string x; std::getline(ss, x, '-');) {
    if (x == "pt") x = "part", any = true;
    else if (x == "part") x = "pt", any = true;
    w.push_back(x);
  }
  if (!any) return {};
  std::string out;
  for (const auto& x : w) out += (out.empty() ? "" : "-") + x;
  return out;
}

// A slug without a leading "the-" ("" when it has none).
std::string withoutThe(const std::string& s) { return s.rfind("the-", 0) == 0 && s.size() > 4 ? s.substr(4) : std::string(); }

bool plainSlug(const std::string& s) {
  if (s.empty() || s.size() > 200 || s.front() == '-' || s.back() == '-') return false;
  for (char c : s)
    if (!(std::islower(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)) || c == '-')) return false;
  return true;
}

// The loose forms of a name, for matching a page to a file: its slugs in a few spellings without
// the hyphens, "part" read as "pt".
std::set<std::string> looseForms(const std::string& text) {
  std::set<std::string> out;
  for (unsigned mode : {unsigned(kBase), unsigned(kSpellOut), unsigned(kAmpAnd), unsigned(kAmpAnd | kSpellOut)}) {
    std::string s = slugWith(text, mode);
    if (const std::string p = swapPart(s); !p.empty() && s.find("part") != std::string::npos) s = p;
    s.erase(std::remove(s.begin(), s.end(), '-'), s.end());
    if (!s.empty()) out.insert(s);
  }
  return out;
}

bool overlap(const std::set<std::string>& a, const std::set<std::string>& b) {
  for (const auto& x : a)
    if (b.count(x)) return true;
  return false;
}

// ---- page text ------------------------------------------------------------------

void appendUtf8(std::string& out, uint32_t c) {
  if (c < 0x80) {
    out += static_cast<char>(c);
  } else if (c < 0x800) {
    out += static_cast<char>(0xC0 | (c >> 6));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    out += static_cast<char>(0xE0 | (c >> 12));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x110000) {
    out += static_cast<char>(0xF0 | (c >> 18));
    out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  }
}

std::string decodeEntities(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out += s[i];
      continue;
    }
    const size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      out += s[i];
      continue;
    }
    const std::string e = s.substr(i + 1, semi - i - 1);
    uint32_t c = 0;
    if (e == "amp") c = '&';
    else if (e == "lt") c = '<';
    else if (e == "gt") c = '>';
    else if (e == "quot") c = '"';
    else if (e == "apos") c = '\'';
    else if (e == "nbsp") c = ' ';
    else if (e.size() > 1 && e[0] == '#') c = static_cast<uint32_t>(std::strtoul(e.c_str() + (e[1] == 'x' || e[1] == 'X' ? 2 : 1), nullptr, e[1] == 'x' || e[1] == 'X' ? 16 : 10));
    if (c == 0) {
      out += s[i];
      continue;
    }
    appendUtf8(out, c);
    i = semi;
  }
  return out;
}

// The text of an HTML fragment: tags and comments out, entities read, spaces joined, trimmed.
std::string textOf(const std::string& html) {
  std::string t;
  for (size_t i = 0; i < html.size(); ++i) {
    if (html[i] == '<') {
      const size_t e = html.compare(i, 4, "<!--") == 0 ? html.find("-->", i) : html.find('>', i);
      if (e == std::string::npos) break;
      i = e + (html.compare(i, 4, "<!--") == 0 ? 2 : 0);
      t += ' ';
      continue;
    }
    t += html[i];
  }
  t = decodeEntities(t);
  std::string out;
  bool space = false;
  for (char c : t) {
    if (std::isspace(static_cast<unsigned char>(c))) {
      space = !out.empty();
      continue;
    }
    if (space) out += ' ';
    space = false;
    out += c;
  }
  return out;
}

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

// The inner HTML of the element that starts at `open` ("<h1 ..."), or "" (no end tag).
std::string innerAt(const std::string& html, size_t open, const std::string& tag) {
  const size_t gt = html.find('>', open);
  if (gt == std::string::npos) return {};
  const size_t end = lower(html.substr(gt, std::min<size_t>(html.size() - gt, 20000))).find("</" + tag);
  if (end == std::string::npos) return {};
  return html.substr(gt + 1, end - 1);
}

// The value of attribute `name` in the tag that starts at `open`.
std::string attrAt(const std::string& html, size_t open, const std::string& name) {
  const size_t gt = html.find('>', open);
  if (gt == std::string::npos) return {};
  const std::string tag = html.substr(open, gt - open);
  for (size_t at = tag.find(name + "="); at != std::string::npos; at = tag.find(name + "=", at + 1)) {
    if (at > 0 && !std::isspace(static_cast<unsigned char>(tag[at - 1]))) continue;
    size_t v = at + name.size() + 1;
    if (v >= tag.size()) return {};
    const char q = tag[v];
    if (q == '"' || q == '\'') {
      const size_t e = tag.find(q, v + 1);
      return e == std::string::npos ? std::string() : decodeEntities(tag.substr(v + 1, e - v - 1));
    }
    size_t e = v;
    while (e < tag.size() && !std::isspace(static_cast<unsigned char>(tag[e]))) ++e;
    return decodeEntities(tag.substr(v, e - v));
  }
  return {};
}

// Every "<a ...>text</a>" of a fragment: (href, text).
std::vector<std::pair<std::string, std::string>> anchors(const std::string& html) {
  std::vector<std::pair<std::string, std::string>> out;
  const std::string low = lower(html);
  for (size_t at = low.find("<a"); at != std::string::npos; at = low.find("<a", at + 2)) {
    if (at + 2 < low.size() && !std::isspace(static_cast<unsigned char>(low[at + 2])) && low[at + 2] != '>') continue;
    const size_t gt = low.find('>', at);
    const size_t end = low.find("</a", at);
    if (gt == std::string::npos || end == std::string::npos || end < gt) continue;
    out.emplace_back(attrAt(html, at, "href"), textOf(html.substr(gt + 1, end - gt - 1)));
  }
  return out;
}

// "/songs/artists/felt" or "https://www.tracklib.com/songs/artists/felt": "felt"; else "".
std::string artistHref(const std::string& href) {
  std::string h = href;
  for (const char* host : {"https://www.tracklib.com", "https://tracklib.com"})
    if (h.rfind(host, 0) == 0) h = h.substr(std::string(host).size());
  const std::string pre = "/songs/artists/";
  if (h.rfind(pre, 0) != 0) return {};
  std::string s = h.substr(pre.size());
  while (!s.empty() && s.back() == '/') s.pop_back();
  return plainSlug(s) ? s : std::string();
}

void putField(Page& p, const std::string& label, const std::string& ddHtml) {
  const std::string l = lower(textOf(label));
  std::vector<std::string> vals;
  for (const auto& [href, text] : anchors(ddHtml))
    if (!text.empty()) vals.push_back(text);
  if (vals.empty()) {
    const std::string t = textOf(ddHtml);
    if (!t.empty()) vals.push_back(t);
  }
  if (vals.empty()) return;
  if (l == "release year" || l == "year" || l == "released") {
    p.year = vals.front();
  } else if (l == "genres" || l == "genre") {
    p.genres = vals;
  } else if (l == "key") {
    p.key = vals.front();
  } else if (l == "label") {
    p.label = vals.front();
  } else if (l == "region" || l == "country") {
    p.region = vals.front();
  } else if (l == "license" || l == "licence" || l == "license category" || l == "licence category") {
    const std::string v = vals.front();
    bool ok = !v.empty() && v.size() <= 3;
    for (char c : v) ok = ok && std::isalnum(static_cast<unsigned char>(c));
    if (ok) p.licence = v;
  }
}

// ---- cache ----------------------------------------------------------------------

struct Entry {
  OnlineInfo info;
  int64_t when = 0;
};

std::map<std::string, Entry> readCache(const std::string& path) {
  std::map<std::string, Entry> out;
  if (path.empty()) return out;
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) return out;
  std::stringstream ss;
  ss << f.rdbuf();
  Json j;
  if (!jsonParse(ss.str(), j) || j.type != Json::Type::Object) return out;
  const Json* songs = j.find("songs");
  if (!songs || songs->type != Json::Type::Object) return out;
  for (const auto& [k, o] : songs->object) {
    if (o.type != Json::Type::Object) continue;
    Entry e;
    e.when = static_cast<int64_t>(o.num("when"));
    OnlineInfo& n = e.info;
    n.state = o.text("state"), n.url = o.text("url"), n.licence = o.text("licence"), n.year = o.text("year");
    n.genres = o.text("genres"), n.key = o.text("key"), n.label = o.text("label"), n.region = o.text("region"), n.note = o.text("note");
    if ((n.state == "found" && !n.licence.empty()) || n.state == "missing") out[k] = e;
  }
  return out;
}

void writeCache(const std::string& path, const std::map<std::string, Entry>& c) {
  if (path.empty()) return;
  Json j = Json::makeObject();
  j.object["v"] = Json::makeNumber(1);
  Json songs = Json::makeObject();
  for (const auto& [k, e] : c) {
    Json o = Json::makeObject();
    auto put = [&](const char* key, const std::string& v) {
      if (!v.empty()) o.object[key] = Json::makeString(v);
    };
    const OnlineInfo& n = e.info;
    put("state", n.state), put("url", n.url), put("licence", n.licence), put("year", n.year), put("genres", n.genres);
    put("key", n.key), put("label", n.label), put("region", n.region), put("note", n.note);
    o.object["when"] = Json::makeNumber(static_cast<double>(e.when));
    songs.object[k] = o;
  }
  j.object["songs"] = songs;
  std::error_code ec;
  fs::create_directories(fs::u8path(path).parent_path(), ec);
  writeFileAtomic(path, jsonCompact(j));
}

bool fresh(const Entry& e, int64_t now) {
  const int64_t days = e.info.state == "found" ? kCacheDays : kMissingCacheDays;
  return e.when <= now + 3600 && now - e.when < days * 86400;  // (a clock set back: asked again)
}

}  // namespace

std::string slug(const std::string& text) { return slugWith(text, kBase); }

std::vector<Query> queriesFor(const Report& r) {
  std::vector<Query> out;
  std::map<std::string, const FileRow*> byPath;
  for (const FileRow& f : r.files) byPath[f.path] = &f;
  for (const SongRow& s : r.songs) {
    // The Tracklib name of the song: one of its own files first (a song merged into it after).
    NameInfo name;
    for (int pass = 0; pass < 2 && !name.tracklib; ++pass)
      for (const std::string& path : s.files) {
        auto it = byPath.find(path);
        if (it == byPath.end()) continue;
        const FileRow& f = *it->second;
        if (pass == 0 && f.autoSong != s.key) continue;
        NameInfo n = f.info;
        if (!n.tracklib && f.derived) n = parseName(f.origin.source);
        if (n.tracklib && !n.song.empty()) {
          name = n;
          break;
        }
      }
    if (!name.tracklib) continue;  // not named like a Tracklib download: skipped
    Query q;
    q.key = s.key;
    auto add = [&](const std::string& a, const std::string& t) {
      if (a.empty() || t.empty()) return;
      for (const auto& x : q.names)
        if (x.first == a && x.second == t) return;
      q.names.emplace_back(a, t);
    };
    if (!s.fields.artist.empty() || !s.fields.title.empty())
      add(!s.fields.artist.empty() ? s.fields.artist : s.artist, !s.fields.title.empty() ? s.fields.title : s.title);
    add(s.artist, s.title);  // the report's guess (an artist known from another file)
    for (size_t at = name.song.find('-'); at != std::string::npos; at = name.song.find('-', at + 1)) {
      std::string a = name.song.substr(0, at), t = name.song.substr(at + 1);
      while (!a.empty() && a.back() == ' ') a.pop_back();
      while (!t.empty() && t.front() == ' ') t.erase(0, 1);
      add(a, t);
    }
    if (!q.names.empty()) out.push_back(q);
  }
  return out;
}

std::vector<std::pair<std::string, std::string>> candidates(const Query& q) {
  std::vector<std::pair<std::string, std::string>> out;
  auto add = [&](const std::string& a, const std::string& t) {
    if (static_cast<int>(out.size()) >= kMaxTries || !plainSlug(a) || !plainSlug(t)) return;
    for (const auto& x : out)
      if (x.first == a && x.second == t) return;
    out.emplace_back(a, t);
  };
  // 1. each name as the store writes slugs; 2. other spellings of each.
  for (const auto& [a, t] : q.names) add(slugWith(a, kBase), slugWith(t, kBase));
  for (const auto& [a, t] : q.names) {
    for (unsigned mode : {unsigned(kPunctSplits), unsigned(kAmpAnd), unsigned(kSpellOut)}) add(slugWith(a, mode), slugWith(t, mode));
    const std::string ab = slugWith(a, kBase), tb = slugWith(t, kBase);
    if (const std::string p = swapPart(tb); !p.empty()) add(ab, p);
    if (const std::string n = withoutThe(ab); !n.empty()) add(n, tb);
  }
  return out;
}

std::string pageUrl(const std::string& artistSlug, const std::string& titleSlug) {
  if (!plainSlug(artistSlug) || !plainSlug(titleSlug)) return {};
  return std::string(kSongPages) + artistSlug + "/" + titleSlug;
}

Page parsePage(const std::string& html) {
  Page p;
  const std::string low = lower(html);
  // The title: the page's main heading, else its <title> ("<Title> by <Artist> | ...").
  if (const size_t h1 = low.find("<h1"); h1 != std::string::npos) p.title = textOf(innerAt(html, h1, "h1"));
  std::string docTitle;
  if (const size_t t = low.find("<title"); t != std::string::npos) docTitle = textOf(innerAt(html, t, "title"));
  if (const size_t bar = docTitle.rfind(" | "); bar != std::string::npos) docTitle = docTitle.substr(0, bar);
  const size_t by = docTitle.rfind(" by ");
  if (p.title.empty() && by != std::string::npos) p.title = docTitle.substr(0, by);
  // The artist: the "by <artist>" link to the artist's page, else the <title>.
  for (size_t at = low.find(">by"); at != std::string::npos && p.artistSlug.empty(); at = low.find(">by", at + 3)) {
    const std::string near = html.substr(at, std::min<size_t>(600, html.size() - at));
    for (const auto& [href, text] : anchors(near)) {
      if (const std::string s = artistHref(href); !s.empty() && !text.empty()) {
        p.artistSlug = s, p.artist = text;
        break;
      }
    }
  }
  if (p.artist.empty() && by != std::string::npos) p.artist = docTitle.substr(by + 4);
  // The fields: "<dt>Label</dt><dd>value(s)</dd>".
  for (size_t dt = low.find("<dt"); dt != std::string::npos; dt = low.find("<dt", dt + 3)) {
    if (dt + 3 < low.size() && low[dt + 3] != '>' && !std::isspace(static_cast<unsigned char>(low[dt + 3]))) continue;
    const std::string label = innerAt(html, dt, "dt");
    const size_t dd = low.find("<dd", dt);
    const size_t nextDt = low.find("<dt", dt + 3);
    if (dd == std::string::npos || (nextDt != std::string::npos && nextDt < dd)) continue;
    putField(p, label, innerAt(html, dd, "dd"));
  }
  // The licence also from its link alone ("...license_category__in=1">C</a>), wherever it is.
  if (p.licence.empty())
    for (size_t at = low.find("license_category"); at != std::string::npos && p.licence.empty(); at = low.find("license_category", at + 16)) {
      const size_t a = low.rfind("<a", at);
      if (a == std::string::npos || at - a > 600) continue;
      const size_t gt = low.find('>', at), end = low.find("</a", at);
      if (gt == std::string::npos || end == std::string::npos || end < gt) continue;
      putField(p, "license", html.substr(a, end + 4 - a));
    }
  return p;
}

bool matches(const Page& p, const Query& q) {
  if (p.title.empty()) return false;
  const std::set<std::string> title = looseForms(p.title), artist = looseForms(p.artist);
  for (const auto& [a, t] : q.names) {
    if (!overlap(title, looseForms(t))) continue;
    if (p.artist.empty() && p.artistSlug.empty()) return true;  // (the address names the artist)
    if (overlap(artist, looseForms(a))) return true;
    if (!p.artistSlug.empty())
      for (unsigned mode : {unsigned(kBase), unsigned(kPunctSplits), unsigned(kAmpAnd), unsigned(kSpellOut)})
        if (slugWith(a, mode) == p.artistSlug) return true;
  }
  return false;
}

std::string dateText(int64_t t) {
  int64_t z = (t >= 0 ? t : t - 86399) / 86400 + 719468;  // days to a civil date (proleptic Gregorian)
  const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  const int64_t doe = z - era * 146097;
  const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = yoe + era * 400;
  const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const int64_t mp = (5 * doy + 2) / 153;
  const int64_t d = doy - (153 * mp + 2) / 5 + 1;
  const int64_t m = mp < 10 ? mp + 3 : mp - 9;
  if (m <= 2) ++y;
  char b[16];
  std::snprintf(b, sizeof b, "%04d-%02d-%02d", static_cast<int>(y), static_cast<int>(m), static_cast<int>(d));
  return b;
}

std::string defaultCachePath() { return (fs::u8path(platform::cacheRoot()) / "gridline" / "tracklib-songs.json").u8string(); }

Run lookup(const std::vector<Query>& queries, const Options& o) {
  Run run;
  if (!o.enabled || !o.fetch) {
    for (const Query& q : queries) run.results.push_back(Result{q.key, {}, false});
    return run;
  }
  const int64_t now = o.now ? o.now : static_cast<int64_t>(std::time(nullptr));
  const auto clock = o.clock ? o.clock : []() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  };
  const auto cancelled = [&]() { return o.cancel && o.cancel->load(); };
  const auto sleep = [&](double seconds) {
    if (seconds <= 0) return;
    if (o.sleep) return o.sleep(seconds);
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!cancelled() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  };
  std::map<std::string, Entry> cache = readCache(o.cachePath);
  bool cacheChanged = false;
  double last = -1e18;
  bool stop = o.networkOff;  // no requests from here on (cached results still count)
  // One request at a time, kMinGap apart; one more try after a failure; 429 waits its Retry-After.
  // false: stop the run (no connection, asked to wait too long, cancelled).
  auto request = [&](const std::string& url, update::HttpResult& h) {
    bool retried = false, waited = false;
    for (;;) {
      sleep(kMinGap - (clock() - last));
      if (cancelled()) return run.cancelled = true, false;
      last = clock();
      run.urls.push_back(url);
      h = o.fetch(url);
      if (h.offline) return run.offline = true, false;
      if (h.status == 429) {
        const int wait = h.retryAfter >= 0 ? h.retryAfter : 5;
        if (waited || wait > kMaxRetryAfter) return run.limited = true, false;
        waited = true;
        sleep(wait);
        last = clock();
        continue;
      }
      if ((h.status == 0 || h.status >= 500) && !retried) {
        retried = true;
        continue;
      }
      return true;
    }
  };
  for (const Query& q : queries) {
    Result res{q.key, {}, false};
    const auto cands = candidates(q);
    if (cands.empty()) {
      run.results.push_back(res);
      continue;
    }
    const std::string ckey = cands.front().first + "/" + cands.front().second;
    if (auto it = cache.find(ckey); it != cache.end() && fresh(it->second, now)) {
      res.info = it->second.info;
      res.info.date = dateText(it->second.when);
      res.cached = true;
      run.results.push_back(res);
      continue;
    }
    if (stop || cancelled()) {
      run.cancelled = run.cancelled || cancelled();
      run.results.push_back(res);
      continue;
    }
    bool found = false, oddPage = false, unsure = false;
    for (const auto& [a, t] : cands) {
      const std::string url = pageUrl(a, t);
      update::HttpResult h;
      if (!request(url, h)) {
        stop = true;
        break;
      }
      if (h.status == 200) {
        const Page p = parsePage(h.body);
        if (!p.readable()) {
          oddPage = true;  // the page is there but does not read as a song page (laid out differently)
          continue;
        }
        if (!matches(p, q)) continue;  // another song at that address
        OnlineInfo& n = res.info;
        n.state = "found", n.url = url, n.licence = p.licence, n.year = p.year, n.key = p.key, n.label = p.label, n.region = p.region;
        for (const auto& g : p.genres) n.genres += (n.genres.empty() ? "" : ", ") + g;
        found = true;
        break;
      }
      if (h.status != 404 && h.status != 410) unsure = true;  // refused or failing: not "no page"
    }
    if (stop && !found) {
      res.info = OnlineInfo{};
      run.results.push_back(res);
      continue;
    }
    if (!found) {
      res.info.state = "missing";
      res.info.note = oddPage ? "the page looks different" : "no song page";
    }
    res.info.date = dateText(now);
    if (found || (!oddPage && !unsure)) {  // a page read or plainly missing: kept; doubt is asked again
      Entry e;
      e.info = res.info;
      e.info.date.clear();
      e.when = now;
      cache[ckey] = e;
      cacheChanged = true;
    }
    run.results.push_back(res);
  }
  if (cacheChanged) writeCache(o.cachePath, cache);
  return run;
}

bool apply(Saved& s, const std::vector<Result>& results) {
  bool changed = false;
  for (const Result& r : results) {
    if (r.info.state.empty() || r.key.empty()) continue;
    SongFields& f = s.songs[r.key];
    const SongFields before = f;
    if (r.info.state == "found") {
      const bool chosen = f.categoryFrom == "you" || (!f.category.empty() && f.categoryFrom != "online");
      if (!chosen && !r.info.licence.empty()) f.category = r.info.licence, f.categoryFrom = "online";
      f.online = r.info;
    } else if (f.online.state != "found") {  // a song found before keeps what its page said
      f.online = r.info;
    }
    if (!(f == before)) changed = true;
    if (f == SongFields{}) s.songs.erase(r.key);
  }
  return changed;
}

}  // namespace gl::receipt::online
