// Gridline - translation hook (see I18n.h).
#include "I18n.h"
#include <filesystem>
#include <fstream>
#include <list>
#include <map>
#include <set>
#include <cstdlib>
#include <sstream>
#include <unordered_map>
#include "Json.h"

namespace gl::i18n {

namespace fs = std::filesystem;

namespace {
using Cache = std::unordered_map<std::string, std::string>;
struct State {
  std::string code = "en";
  std::map<std::string, std::string> catalogue;
  Cache cache;               // stable storage for tr()
  std::list<Cache> retired;  // earlier languages' texts: pointers handed out stay valid
  std::unordered_map<const char*, const char*> reverse;  // K-93: tr() result -> its English text (cache only)
  size_t reverseSize = 0;
};
State& st() {
  static State s;
  return s;
}

const char* accent(char c) {
  switch (c) {
    case 'a': return "\xC3\xA0";
    case 'e': return "\xC3\xA9";
    case 'i': return "\xC3\xAE";
    case 'o': return "\xC3\xB6";
    case 'u': return "\xC3\xBA";
    case 'c': return "\xC3\xA7";
    case 'n': return "\xC3\xB1";
    case 'y': return "\xC3\xBD";
    case 'A': return "\xC3\x80";
    case 'E': return "\xC3\x89";
    case 'I': return "\xC3\x8E";
    case 'O': return "\xC3\x96";
    case 'U': return "\xC3\x9A";
    case 'C': return "\xC3\x87";
    case 'N': return "\xC3\x91";
    default: return nullptr;
  }
}

std::string readFile(const fs::path& p, bool* ok = nullptr) {
  std::ifstream is(p, std::ios::binary);
  if (ok) *ok = static_cast<bool>(is);
  std::stringstream ss;
  ss << is.rdbuf();
  return ss.str();
}

// One PO string literal ("..." with C escapes) starting at s[i] == '"'.
bool poLiteral(const std::string& s, size_t& i, std::string& out) {
  if (i >= s.size() || s[i] != '"') return false;
  for (++i; i < s.size(); ++i) {
    char c = s[i];
    if (c == '"') {
      ++i;
      return true;
    }
    if (c != '\\') {
      out += c;
      continue;
    }
    if (++i >= s.size()) return false;
    switch (s[i]) {
      case 'n': out += '\n'; break;
      case 't': out += '\t'; break;
      case 'r': out += '\r'; break;
      case '\\': out += '\\'; break;
      case '"': out += '"'; break;
      default: out += s[i]; break;
    }
  }
  return false;
}
}  // namespace

std::string pseudo(const std::string& s) {
  size_t idPos = s.find("##");
  std::string text = s.substr(0, idPos), id = idPos == std::string::npos ? "" : s.substr(idPos);
  if (text.empty()) return s;
  std::string out = "[";
  size_t letters = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (c == '%') {  // copy a printf conversion unchanged
      out += c;
      while (++i < text.size()) {
        out += text[i];
        if (std::string("diouxXeEfgGcspn%").find(text[i]) != std::string::npos) break;
      }
      continue;
    }
    if (const char* a = accent(c))
      out += a;
    else
      out += c;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) ++letters;
  }
  out += std::string((letters + 2) / 3, '~');  // ~30% longer
  out += "]";
  return out + id;
}

bool parsePo(const std::string& text, std::vector<std::pair<std::string, std::string>>& out, std::string* languageName) {
  std::istringstream in(text);
  std::string line, id, str, *cur = nullptr;
  bool haveEntry = false, ok = true;
  auto flush = [&]() {
    if (haveEntry) {
      if (id.empty()) {  // header: "Language-Name: Deutsch\n"
        if (languageName) {
          size_t p = str.find("Language-Name:");
          if (p != std::string::npos) {
            size_t e = str.find('\n', p);
            std::string v = str.substr(p + 14, e == std::string::npos ? std::string::npos : e - p - 14);
            while (!v.empty() && (v.front() == ' ')) v.erase(v.begin());
            while (!v.empty() && (v.back() == ' ' || v.back() == '\r')) v.pop_back();
            *languageName = v;
          }
        }
      } else if (!str.empty()) {
        out.emplace_back(id, str);
      }
    }
    id.clear(), str.clear(), cur = nullptr, haveEntry = false;
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || line[i] == '#') continue;
    if (line.compare(i, 6, "msgid ") == 0) {
      flush();
      haveEntry = true;
      cur = &id;
      i += 6;
    } else if (line.compare(i, 7, "msgstr ") == 0) {
      cur = &str;
      i += 7;
    } else if (line[i] != '"' || !cur) {
      continue;  // msgctxt / plural forms: not used by Gridline
    }
    i = line.find('"', i);
    if (i == std::string::npos || !poLiteral(line, i, *cur)) ok = false;
  }
  flush();
  return ok;
}

namespace {
// The template's texts (gridline.pot), unescaped as a catalogue's are, so a catalogue counts only
// the texts the interface still has (entries for texts since removed do not count).
std::set<std::string> potTexts(const std::string& dir) {
  bool ok = false;
  std::string text = readFile(fs::path(dir) / "gridline.pot", &ok);
  std::set<std::string> out;
  if (!ok) return out;
  // parsePo drops entries without a translation: give each one a stand-in.
  std::string filled;
  filled.reserve(text.size() + text.size() / 8);
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    filled += line == "msgstr \"\"" ? std::string("msgstr \"-\"") : line;
    filled += '\n';
  }
  std::vector<std::pair<std::string, std::string>> entries;
  parsePo(filled, entries);
  for (auto& e : entries)
    if (!e.first.empty()) out.insert(std::move(e.first));
  return out;
}
}  // namespace

bool offered(const Language& l) {
  if (l.code == "en" || l.code == "pseudo") return true;
  return l.coveragePercent() >= kOfferedCoverage;
}

std::string startupLanguage(const std::string& saved, const std::string& dir) {
  if (const char* e = std::getenv("GRIDLINE_LANG"); e && *e) return e;  // tests and translators: any catalogue
  if (saved.empty() || saved == "en" || saved == "pseudo") return saved;
  for (const auto& l : available(dir))
    if (l.code == saved) return offered(l) ? saved : std::string("en");
  return "en";
}

std::vector<Language> available(const std::string& dir) {
  const std::set<std::string> pot = potTexts(dir);
  const int potTotal = static_cast<int>(pot.size());
  auto known = [&](const std::string& k) { return pot.empty() || pot.count(k) > 0; };
  std::vector<Language> out;
  out.push_back({"en", "English", potTotal, potTotal});
  std::error_code ec;
  std::map<std::string, Language> found;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const auto ext = it->path().extension().string();
    const std::string code = it->path().stem().string();
    if (code == "en" || code == "pseudo" || found.count(code)) continue;
    if (ext == ".json") {
      Json j;
      if (!jsonParse(readFile(it->path()), j) || !j.is(Json::Type::Object)) continue;
      int n = 0;
      if (const Json* strs = j.find("strings"); strs && strs->is(Json::Type::Object))
        for (const auto& [k, v] : strs->object)
          if (v.is(Json::Type::String) && !v.str.empty() && known(k)) ++n;
      found[code] = Language{code, j.text("name", code), n, potTotal};
    } else if (ext == ".po") {
      std::vector<std::pair<std::string, std::string>> entries;
      std::string name;
      if (!parsePo(readFile(it->path()), entries, &name)) continue;
      int n = 0;
      for (const auto& e : entries)
        if (known(e.first)) ++n;
      found[code] = Language{code, name.empty() ? code : name, n, potTotal};
    }
  }
  for (const auto& [code, lang] : found) out.push_back(lang);
  out.push_back({"pseudo", "Pseudo (layout test)", potTotal, potTotal});
  return out;
}

bool setLanguage(const std::string& code, const std::string& dir, std::string* err) {
  State& s = st();
  if (!s.cache.empty()) s.retired.push_back(std::move(s.cache));  // node storage moves: old pointers stay valid
  s.cache = Cache();
  s.reverse.clear();
  s.reverseSize = 0;
  s.catalogue.clear();
  s.code = "en";
  if (code.empty() || code == "en") return true;
  if (code == "pseudo") {
    s.code = code;
    return true;
  }
  bool ok = false;
  std::string text = readFile(fs::path(dir) / (code + ".po"), &ok);
  if (ok) {
    std::vector<std::pair<std::string, std::string>> entries;
    if (!parsePo(text, entries)) {
      if (err) *err = "language file invalid: " + code + ".po";
      return false;
    }
    for (auto& [k, v] : entries) s.catalogue[k] = v;
  } else {
    text = readFile(fs::path(dir) / (code + ".json"), &ok);
    Json j;
    if (!ok || !jsonParse(text, j) || !j.is(Json::Type::Object)) {
      if (err) *err = "language file missing or invalid: " + code;
      return false;
    }
    if (const Json* strs = j.find("strings"); strs && strs->is(Json::Type::Object))
      for (const auto& [k, v] : strs->object)
        if (v.is(Json::Type::String) && !v.str.empty()) s.catalogue[k] = v.str;
  }
  s.code = code;
  return true;
}

const std::string& language() { return st().code; }
size_t activeCatalogueSize() { return st().catalogue.size(); }

std::string plural(long n, const char* one, const char* other) {
  const std::string form = tr(n == 1 ? one : other);
  const size_t at = form.find("%d");
  if (at == std::string::npos) return form;
  return form.substr(0, at) + std::to_string(n) + form.substr(at + 2);
}

std::string trMessage(const std::string& text) {
  State& s = st();
  if (s.code == "en" || text.empty()) return text;
  if (s.code == "pseudo") return text.front() == '[' && text.find(']') != std::string::npos ? text : pseudo(text);
  if (auto c = s.catalogue.find(text); c != s.catalogue.end()) return c->second;
  for (size_t i = text.size(); i-- > 1;) {
    if (text[i] != ' ' && !(text[i] == ':' && (i + 1 == text.size() || text[i + 1] == ' '))) continue;
    auto c = s.catalogue.find(text.substr(0, i));
    if (c != s.catalogue.end() && !c->second.empty()) return c->second + text.substr(i);
  }
  return text;
}

const char* tr(const char* english) {
  State& s = st();
  if (s.code == "en" || !english || !*english) return english;
  auto it = s.cache.find(english);
  if (it != s.cache.end()) return it->second.c_str();
  std::string out;
  if (s.code == "pseudo") {
    // Already pseudo text (a caller translated before a widget did): unchanged.
    const std::string e = english;
    const size_t idPos = e.find("##");
    const std::string text = e.substr(0, idPos);
    out = text.size() >= 2 && text.front() == '[' && text.find(']') != std::string::npos ? e : pseudo(e);
  } else {
    std::string key = english;
    size_t idPos = key.find("##");
    std::string text = key.substr(0, idPos), id = idPos == std::string::npos ? "" : key.substr(idPos);
    auto c = s.catalogue.find(text);
    out = c != s.catalogue.end() ? c->second + id : key;
  }
  return s.cache.emplace(english, std::move(out)).first->second.c_str();
}

const char* source(const char* shown) {
  State& s = st();
  if (!shown || s.code == "en") return shown;
  if (s.reverseSize != s.cache.size()) {
    s.reverse.clear();
    for (const auto& [en, text] : s.cache) s.reverse.emplace(text.c_str(), en.c_str());
    s.reverseSize = s.cache.size();
  }
  auto it = s.reverse.find(shown);
  return it == s.reverse.end() ? shown : it->second;
}

}  // namespace gl::i18n
