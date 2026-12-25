// Gridline - translation hook (see I18n.h).
#include "I18n.h"

#include <cstdarg>
#include <mutex>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <list>
#include <map>
#include <set>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include "Json.h"
#include "Log.h"

namespace gl::i18n {

namespace fs = std::filesystem;

namespace {
using Cache = std::unordered_map<std::string, std::string>;
struct State {
  std::string code = "en";
  std::map<std::string, std::string> catalogue;
  std::map<std::string, std::string> help;  // H10: assets/i18n/help/<code>.po, "<topic id>\x04<English>" -> text
  Cache cache;               // stable storage for tr()
  std::list<Cache> retired;  // earlier languages' texts: pointers handed out stay valid
  std::unordered_map<const char*, const char*> reverse;  // K-93: tr() result -> its English text (cache only)
  size_t reverseSize = 0;
  // K-471 P3: a first look-up by the caller's pointer (a literal's address never changes), checked
  // against the English text it was made for (a reused buffer with other text misses), before the
  // string map, which needs a std::string of the text (hashing it, and allocating above 15 bytes).
  struct ByPointer {
    const std::string* english = nullptr;  // the key in `cache` (node storage: stable)
    const char* out = nullptr;
  };
  std::unordered_map<const char*, ByPointer> byPointer;
  std::string dir;                         // K-482: the language folder (its gridline.pot: the interface's texts)
  std::unordered_set<std::string> interface;  // K-482: gridline.pot's texts, loaded on first use
  bool interfaceLoaded = false;
};
constexpr size_t kByPointerMax = 1 << 16;  // (callers passing changing buffers: started again past this)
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
  std::string line, id, str, ctxt, *cur = nullptr;
  bool haveEntry = false, ok = true, ctxtOpen = false;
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
        out.emplace_back(ctxt.empty() ? id : ctxt + '\x04' + id, str);  // H10: a context keys "<ctxt>\x04<msgid>"
      }
    }
    id.clear(), str.clear(), ctxt.clear(), cur = nullptr, haveEntry = false, ctxtOpen = false;
  };
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    size_t i = line.find_first_not_of(" \t");
    if (i == std::string::npos || line[i] == '#') continue;
    if (line.compare(i, 8, "msgctxt ") == 0) {  // H10: help catalogues key texts by topic id
      flush();
      ctxtOpen = true;
      cur = &ctxt;
      i += 8;
    } else if (line.compare(i, 6, "msgid ") == 0) {
      if (!ctxtOpen) flush();
      ctxtOpen = false;
      haveEntry = true;
      cur = &id;
      i += 6;
    } else if (line.compare(i, 7, "msgstr ") == 0) {
      cur = &str;
      i += 7;
    } else if (line[i] != '"' || !cur) {
      continue;  // plural forms: not used by Gridline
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

namespace {
// K-535 (pluralf hardening): the printf conversions a text would take, in order: for each, its position (n$),
// whether its width or precision is an argument (*), its length and its conversion (%i counted as %d); %%, a % before a
// space and a % that starts no conversion are skipped (plain percentages: "50% mix", "0 % holds"). Flags and fixed widths change no argument, so they are left out.
std::string printfConversions(const std::string& t) {
  std::string out;
  for (size_t i = 0; i < t.size(); ++i) {
    if (t[i] != '%') continue;
    size_t j = i + 1;
    if (j < t.size() && t[j] == '%') {
      i = j;
      continue;
    }
    if (j < t.size() && t[j] == ' ') continue;  // a plain percent ("150% or 3/2", "0 % holds"): no format here uses the space flag
    std::string spec;
    size_t k = j;
    while (k < t.size() && t[k] >= '0' && t[k] <= '9') ++k;
    if (k > j && k < t.size() && t[k] == '$') spec += t.substr(j, k - j + 1), j = k + 1;
    while (j < t.size() && std::strchr("-+ #0'", t[j])) ++j;
    if (j < t.size() && t[j] == '*') spec += '*', ++j;
    while (j < t.size() && t[j] >= '0' && t[j] <= '9') ++j;
    if (j < t.size() && t[j] == '.') {
      ++j;
      if (j < t.size() && t[j] == '*') spec += ".*", ++j;
      while (j < t.size() && t[j] >= '0' && t[j] <= '9') ++j;
    }
    while (j < t.size() && std::strchr("hlLqjzt", t[j])) spec += t[j++];
    if (j < t.size() && std::strchr("diouxXeEfFgGaAcspn", t[j])) {
      spec += t[j] == 'i' ? 'd' : t[j];
      out += spec;
      out += ';';
      i = j;
    }
  }
  return out;
}

// A translation that would take other arguments than its English is not used (a format call with it would be
// undefined behaviour): left out of the catalogue, named in the log. Only as a catalogue loads.
bool sameConversions(const std::string& english, const std::string& translated, const std::string& code) {
  if (english.find('%') == std::string::npos && translated.find('%') == std::string::npos) return true;
  if (printfConversions(english) == printfConversions(translated)) return true;
  logging::warning("i18n", code + ": translation left out (its printf conversions differ from the English): \"" + english + "\" -> \"" +
                               translated + "\"");
  return false;
}
}  // namespace

bool setLanguage(const std::string& code, const std::string& dir, std::string* err) {
  State& s = st();
  if (s.dir != dir) s.dir = dir, s.interfaceLoaded = false, s.interface.clear();
  if (!s.cache.empty()) s.retired.push_back(std::move(s.cache));  // node storage moves: old pointers stay valid
  s.cache = Cache();
  s.reverse.clear();
  s.reverseSize = 0;
  s.byPointer.clear();
  s.catalogue.clear();
  s.help.clear();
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
    for (auto& [k, v] : entries)
      if (sameConversions(k, v, code)) s.catalogue[k] = v;
  } else {
    text = readFile(fs::path(dir) / (code + ".json"), &ok);
    Json j;
    if (!ok || !jsonParse(text, j) || !j.is(Json::Type::Object)) {
      if (err) *err = "language file missing or invalid: " + code;
      return false;
    }
    if (const Json* strs = j.find("strings"); strs && strs->is(Json::Type::Object))
      for (const auto& [k, v] : strs->object)
        if (v.is(Json::Type::String) && !v.str.empty() && sameConversions(k, v.str, code)) s.catalogue[k] = v.str;
  }
  {  // H10: the language's help catalogue, when there is one (no file: help falls back to the interface's texts)
    bool helpOk = false;
    const std::string helpText = readFile(fs::path(dir) / "help" / (code + ".po"), &helpOk);
    std::vector<std::pair<std::string, std::string>> entries;
    if (helpOk && parsePo(helpText, entries))
      for (auto& [k, v] : entries) {
        const size_t at = k.find('\x04');  // (help keys: topic id, \x04, the English)
        if (sameConversions(at == std::string::npos ? k : k.substr(at + 1), v, code)) s.help[k] = v;
      }
  }
  s.code = code;
  return true;
}

const char* trHelp(const std::string& topicId, const char* english) {
  State& s = st();
  if (s.code == "en" || !english || !*english) return english;
  if (s.code == "pseudo") return tr(english);
  const std::string key = topicId + '\x04' + english;  // (never an interface text: those hold no \x04)
  if (auto it = s.cache.find(key); it != s.cache.end()) return it->second.c_str();
  auto h = s.help.find(key);
  std::string out = h != s.help.end() ? h->second : std::string(tr(english));
  return s.cache.emplace(key, std::move(out)).first->second.c_str();
}

const std::string& language() { return st().code; }
size_t activeCatalogueSize() { return st().catalogue.size(); }

const char* pluralForm(long n, const char* one, const char* other) { return tr(n == 1 || n == -1 ? one : other); }

std::string plural(long n, const char* one, const char* other) {
  const std::string form = pluralForm(n, one, other);
  const size_t at = form.find("%d");
  if (at == std::string::npos) return form;
  return form.substr(0, at) + std::to_string(n) + form.substr(at + 2);
}

std::string pluralf(long n, const char* one, const char* other, ...) {
  const char* form = pluralForm(n, one, other);
  va_list ap, ap2;
  va_start(ap, other);
  va_copy(ap2, ap);
  const int len = std::vsnprintf(nullptr, 0, form, ap);
  va_end(ap);
  std::string out;
  if (len > 0) {
    out.resize(static_cast<size_t>(len) + 1);
    std::vsnprintf(out.data(), out.size(), form, ap2);
    out.resize(static_cast<size_t>(len));
  }
  va_end(ap2);
  return out;
}

std::string plural(long n, const char* one, const char* other, const std::string& s) {
  std::string r = plural(n, one, other);
  if (const size_t at = r.find("%s"); at != std::string::npos) r.replace(at, 2, s);
  return r;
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

// K-534 (dev): GRIDLINE_DEV_I18N_TRACE=<file> lists every text asked for (sorted, one per line, written
// at exit), so a snapshot shows which strings a layout uses. Off: nothing is recorded.
namespace {
struct I18nTrace {
  std::mutex m;
  std::set<std::string> ids;
  std::string path;
};
I18nTrace* i18nTrace() {
  static I18nTrace* t = [] {
    const char* p = std::getenv("GRIDLINE_DEV_I18N_TRACE");
    if (!p || !*p) return static_cast<I18nTrace*>(nullptr);
    auto* x = new I18nTrace;
    x->path = p;
    std::atexit([] {
      I18nTrace* tr = i18nTrace();
      std::lock_guard<std::mutex> lock(tr->m);
      if (FILE* f = std::fopen(tr->path.c_str(), "wb")) {
        for (const std::string& id : tr->ids) std::fprintf(f, "%s\n", id.c_str());
        std::fclose(f);
      }
    });
    return x;
  }();
  return t;
}
}  // namespace

const char* tr(const char* english) {
  if (I18nTrace* t = english && *english ? i18nTrace() : nullptr) {
    std::lock_guard<std::mutex> lock(t->m);
    t->ids.insert(english);
  }
  State& s = st();
  if (s.code == "en" || !english || !*english) return contextFree(english);
  if (auto p = s.byPointer.find(english); p != s.byPointer.end() && std::strcmp(p->second.english->c_str(), english) == 0)
    return p->second.out;
  auto remember = [&s, english](Cache::const_iterator at) {
    if (s.byPointer.size() >= kByPointerMax) s.byPointer.clear();
    s.byPointer[english] = State::ByPointer{&at->first, at->second.c_str()};
    return at->second.c_str();
  };
  auto it = s.cache.find(english);
  if (it != s.cache.end()) return remember(it);
  std::string out;
  if (s.code == "pseudo") {
    // Already pseudo text (a caller translated before a widget did): unchanged.
    const std::string e = contextFree(english);
    const size_t idPos = e.find("##");
    const std::string text = e.substr(0, idPos);
    out = text.size() >= 2 && text.front() == '[' && text.find(']') != std::string::npos ? e : pseudo(e);
  } else {
    std::string key = contextFree(english);
    size_t idPos = key.find("##");
    std::string text = key.substr(0, idPos), id = idPos == std::string::npos ? "" : key.substr(idPos);
    auto c = english[0] == '\x04' ? s.catalogue.find(std::string(english + 1, contextFree(english) - english - 1) + text)
                                   : s.catalogue.end();  // K-545b: the sense's own entry first ("ctx\x04text")
    if (c == s.catalogue.end()) c = s.catalogue.find(text);
    out = c != s.catalogue.end() ? c->second + id : key;
  }
  return remember(s.cache.emplace(english, std::move(out)).first);
}

const char* trParam(const std::string& name) {
  // "<Part> <number> <setting>"
  const size_t digit = name.find_first_of("0123456789");
  size_t end = digit;
  while (end != std::string::npos && end < name.size() && name[end] >= '0' && name[end] <= '9') ++end;
  if (digit == std::string::npos || digit < 2 || name[digit - 1] != ' ' || end + 1 >= name.size() || name[end] != ' ')
    return tr(name.c_str());
  State& s = st();
  const std::string part = "numbered part\x04" + name.substr(0, digit - 1), setting = "numbered setting\x04" + name.substr(end + 1);
  if (I18nTrace* t = i18nTrace()) {
    std::lock_guard<std::mutex> lock(t->m);
    t->ids.insert("\x04" + part), t->ids.insert("\x04" + setting);
  }
  if (s.code == "en" || s.code == "pseudo" || s.catalogue.count(name) != 0) return tr(name.c_str());
  const std::string key = "\x04numbered\x04" + name;
  if (auto it = s.cache.find(key); it != s.cache.end()) return it->second.c_str();
  const auto p = s.catalogue.find(part), q = s.catalogue.find(setting);
  std::string out = p != s.catalogue.end() && q != s.catalogue.end()
                        ? p->second + name.substr(digit - 1, end - digit + 1) + " \xC2\xB7 " + q->second : name;
  return s.cache.emplace(key, std::move(out)).first->second.c_str();
}

bool interfaceText(const char* shown) {
  State& s = st();
  if (!shown || !*shown) return false;
  if (!s.interfaceLoaded) {
    s.interfaceLoaded = true;
    if (!s.dir.empty())
      for (auto& t : potTexts(s.dir)) {
        if (const size_t c = t.find('\x04'); c != std::string::npos) s.interface.insert(t.substr(c + 1));  // K-545b: a sense's text
        s.interface.insert(t);
      }
  }
  return s.interface.count(source(shown)) > 0;
}

const char* contextFree(const char* english) {
  if (!english || english[0] != '\x04') return english;
  const char* at = std::strchr(english + 1, '\x04');
  return at ? at + 1 : english;
}

const char* source(const char* shown) {
  State& s = st();
  if (!shown || s.code == "en") return contextFree(shown);
  if (s.reverseSize != s.cache.size()) {
    s.reverse.clear();
    for (const auto& [en, text] : s.cache) s.reverse.emplace(text.c_str(), en.c_str());
    s.reverseSize = s.cache.size();
  }
  auto it = s.reverse.find(shown);
  return it == s.reverse.end() ? contextFree(shown) : contextFree(it->second);
}

}  // namespace gl::i18n
