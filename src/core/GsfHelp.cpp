// Gridline — K-482 H3: the .gsfhelp parser and topic resolution (see GsfHelp.h; Python twin tools/help/gsfhelp.py).
#include "core/GsfHelp.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <utility>

#include "core/GsfPath.h"
#include "core/Json.h"

namespace gl::gsf::help {
namespace {

const char* const kOpen = "--- topic";
const char* const kClose = "---";
const char* const kKinds[] = {"window", "part", "control", "menuRow", "command", "pluginParam", "setting", "type", "block"};
const char* const kStatuses[] = {"draft", "reviewed"};

std::string rstrip(std::string s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
  return s;
}
std::string trim(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t')) ++a;
  return rstrip(s.substr(a));
}

// "value   # comment" -> "value" (a '#' after whitespace and before whitespace; ids keep "[#mixer:*]")
std::string stripComment(const std::string& v) {
  for (size_t i = 1; i + 1 < v.size(); ++i)
    if (v[i] == '#' && (v[i - 1] == ' ' || v[i - 1] == '\t') && (v[i + 1] == ' ' || v[i + 1] == '\t')) return v.substr(0, i);
  return v;
}

// "[a, b[x, y]/c]" -> {"a", "b[x, y]/c"}: commas at bracket depth 0 only. False when not a [list].
bool splitList(const std::string& text, std::vector<std::string>& out) {
  const std::string t = trim(text);
  if (t.size() < 2 || t.front() != '[' || t.back() != ']') return false;
  out.clear();
  std::string cur;
  int depth = 0;
  for (size_t i = 1; i + 1 < t.size(); ++i) {
    const char c = t[i];
    if (c == '[') ++depth;
    if (c == ']') --depth;
    if (c == ',' && depth == 0) {
      out.push_back(trim(cur));
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!trim(cur).empty()) out.push_back(trim(cur));
  return true;
}

bool oneOf(const std::string& v, const char* const* list, size_t n) {
  for (size_t i = 0; i < n; ++i)
    if (v == list[i]) return true;
  return false;
}

}  // namespace

std::vector<std::string> Topic::paragraphs() const {
  std::vector<std::string> out;
  std::string cur;
  std::istringstream in(body);
  std::string line;
  while (std::getline(in, line)) {
    if (trim(line).empty()) {
      if (!trim(cur).empty()) out.push_back(trim(cur));
      cur.clear();
    } else {
      cur += (cur.empty() ? "" : "\n") + line;
    }
  }
  if (!trim(cur).empty()) out.push_back(trim(cur));
  return out;
}

bool TopicSet::parseText(const std::string& text, const std::string& file) {
  std::vector<std::string> lines;
  {
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
  }
  const size_t errorsBefore = errors_.size();
  auto err = [&](int line, const std::string& id, const std::string& msg) { errors_.push_back({file, line, id, msg}); };
  size_t i = 0;
  while (i < lines.size()) {
    if (rstrip(lines[i]) != kOpen) {
      if (!trim(lines[i]).empty()) err(static_cast<int>(i) + 1, "", "text outside a topic");
      ++i;
      continue;
    }
    Topic t;
    t.file = file;
    t.line = static_cast<int>(i) + 1;
    ++i;
    bool closed = false;
    bool bad = false;
    std::string paramText;
    while (i < lines.size()) {
      const std::string fl = rstrip(lines[i]);
      if (fl == kClose) {
        closed = true;
        ++i;
        break;
      }
      if (fl.rfind(kOpen, 0) == 0) break;
      const std::string tl = trim(fl);
      if (!tl.empty() && tl[0] != '#') {
        const size_t colon = fl.find(':');
        bool keyOk = colon != std::string::npos && colon > 0;
        for (size_t k = 0; keyOk && k < colon; ++k) keyOk = std::isalpha(static_cast<unsigned char>(fl[k])) != 0;
        if (!keyOk) {
          err(static_cast<int>(i) + 1, t.id, "not 'key: value': " + tl);
          bad = true;
        } else {
          const std::string key = fl.substr(0, colon);
          const std::string value = trim(stripComment(fl.substr(colon + 1)));
          std::vector<std::string>* list = key == "keywords" ? &t.keywords : key == "tags" ? &t.tags : key == "related" ? &t.related
                                         : key == "see" ? &t.see : key == "commands" ? &t.commands : nullptr;
          if (list) {
            if (!splitList(value, *list)) {
              err(static_cast<int>(i) + 1, t.id, key + " is not a [list]");
              bad = true;
            }
          } else if (key == "id") t.id = value;
          else if (key == "kind") t.kind = value;
          else if (key == "type") t.type = value;
          else if (key == "title") t.title = value;
          else if (key == "summary") t.summary = value;
          else if (key == "since") t.since = value;
          else if (key == "issue") t.issue = value;
          else if (key == "status") t.status = value;
          else if (key == "hint") t.hint = value;
          else if (key == "actions") t.actions = value;
          else if (key == "statusline") t.statusLine = value;
          else if (key == "param") paramText = value;
          else {
            err(static_cast<int>(i) + 1, t.id, "unknown key '" + key + "'");
            bad = true;
          }
        }
      }
      ++i;
    }
    if (!closed) {
      err(t.line, t.id, "front matter is not closed by '---'");
      continue;
    }
    std::string body;
    while (i < lines.size() && rstrip(lines[i]) != kOpen) body += lines[i++] + "\n";
    while (!body.empty() && body.back() == '\n') body.pop_back();
    while (!body.empty() && body.front() == '\n') body.erase(body.begin());
    t.body = body;
    if (t.id.empty()) {
      err(t.line, "", "a topic without an id");
      continue;
    }
    if (t.kind.empty()) err(t.line, t.id, "missing kind"), bad = true;
    if (t.title.empty()) err(t.line, t.id, "missing title"), bad = true;
    if (!t.kind.empty() && !oneOf(t.kind, kKinds, sizeof(kKinds) / sizeof(kKinds[0]))) err(t.line, t.id, "unknown kind '" + t.kind + "'"), bad = true;
    if (!t.status.empty() && !oneOf(t.status, kStatuses, 2)) err(t.line, t.id, "unknown status '" + t.status + "'"), bad = true;
    if (!paramText.empty()) {
      if (paramText.find_first_not_of("0123456789") != std::string::npos || paramText.size() > 9) err(t.line, t.id, "param is not an index"), bad = true;
      else t.param = std::stoi(paramText);
    }
    (void)bad;  // a topic with a bad field is still kept, as the Python parser does (the checker stops on any error)
    if (topics_.count(t.id)) {
      const Topic& o = topics_.at(t.id);
      err(t.line, t.id, "duplicate id (also at " + o.file + ":" + std::to_string(o.line) + ")");
      continue;
    }
    if (t.id.find("{n}") != std::string::npos) numbered_.push_back(t.id);
    order_.push_back(t.id);
    topics_.emplace(t.id, std::move(t));
  }
  return errors_.size() == errorsBefore;
}

int TopicSet::loadDir(const std::string& dir) {
  namespace fs = std::filesystem;
  std::error_code ec;
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
    if (it->is_regular_file(ec) && it->path().extension() == ".gsfhelp") files.push_back(it->path());
  std::sort(files.begin(), files.end());
  for (const fs::path& p : files) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    parseText(ss.str(), fs::relative(p, dir, ec).generic_string());
  }
  return static_cast<int>(files.size());
}

bool TopicSet::loadJson(const std::string& text) {
  Json root;
  if (!jsonParse(text, root) || !root.is(Json::Type::Object) || root.num("format") != 1.0) return false;
  const Json* topics = root.find("topics");
  if (!topics || !topics->is(Json::Type::Object)) return false;
  auto list = [](const Json& o, const char* key, std::vector<std::string>& out) {
    if (const Json* a = o.find(key); a && a->is(Json::Type::Array))
      for (const Json& v : a->array)
        if (v.is(Json::Type::String)) out.push_back(v.str);
  };
  for (const auto& [id, o] : topics->object) {
    if (!o.is(Json::Type::Object) || topics_.count(id)) continue;
    Topic t;
    t.id = id;
    t.kind = o.text("kind"), t.type = o.text("type"), t.title = o.text("title"), t.summary = o.text("summary");
    t.body = o.text("body"), t.since = o.text("since"), t.status = o.text("status"), t.issue = o.text("issue");
    t.hint = o.text("hint"), t.actions = o.text("actions"), t.statusLine = o.text("statusline");
    list(o, "keywords", t.keywords), list(o, "tags", t.tags), list(o, "related", t.related), list(o, "see", t.see), list(o, "commands", t.commands);
    if (const Json* p = o.find("param"); p && p->is(Json::Type::Number)) t.param = jsonInt<int>(p->number);
    t.file = "help.json";
    if (t.id.find("{n}") != std::string::npos) numbered_.push_back(t.id);
    order_.push_back(t.id);
    topics_.emplace(t.id, std::move(t));
  }
  return true;
}

const Topic* TopicSet::find(const std::string& id) const {
  auto it = topics_.find(id);
  return it == topics_.end() ? nullptr : &it->second;
}

bool matchesNumbered(const std::string& pattern, const std::string& path) {
  size_t p = 0, s = 0;
  while (p < pattern.size()) {
    if (pattern.compare(p, 3, "{n}") == 0 || pattern.compare(p, 3, "{m}") == 0) {
      const size_t start = s;
      while (s < path.size() && std::isdigit(static_cast<unsigned char>(path[s]))) ++s;
      if (s == start) return false;
      p += 3;
      continue;
    }
    if (s >= path.size() || path[s] != pattern[p]) return false;
    ++p, ++s;
  }
  return s == path.size();
}

namespace {
// matchesNumbered, keeping the digits {n} and {m} stood for
bool numbersOf(const std::string& pattern, const std::string& path, std::string& n, std::string& m) {
  size_t p = 0, s = 0;
  while (p < pattern.size()) {
    if (pattern.compare(p, 3, "{n}") == 0 || pattern.compare(p, 3, "{m}") == 0) {
      const size_t start = s;
      while (s < path.size() && std::isdigit(static_cast<unsigned char>(path[s]))) ++s;
      if (s == start) return false;
      (pattern[p + 1] == 'n' ? n : m) = path.substr(start, s - start);
      p += 3;
      continue;
    }
    if (s >= path.size() || path[s] != pattern[p]) return false;
    ++p, ++s;
  }
  return s == path.size();
}
}  // namespace

std::string fillNumbers(const std::string& text, const std::string& topicId, const std::string& path, const std::string& pluginType) {
  if (text.find("{n}") == std::string::npos && text.find("{m}") == std::string::npos) return text;
  std::vector<std::string> tries{path};
  if (std::string alias = pluginParamAlias(path, pluginType); !alias.empty()) {
    tries.push_back(alias);
    const size_t key = alias.rfind('[');
    if (alias.back() == ']' && key != std::string::npos && key > alias.rfind('/')) tries.push_back(alias.substr(0, key));
  }
  for (const std::string& at : tries) {
    std::string n, m;
    if (!numbersOf(topicId, at, n, m)) continue;
    std::string out = text;
    for (const auto& [mark, value] : {std::pair<const char*, const std::string*>{"{n}", &n}, {"{m}", &m}})
      if (!value->empty())
        for (size_t i; (i = out.find(mark)) != std::string::npos;) out.replace(i, 3, *value);
    return out;
  }
  return text;
}

const Topic* TopicSet::own(const std::string& path) const {
  if (const Topic* t = find(path)) return t;
  const std::string tpl = templateOf(path);
  if (const Topic* t = find(tpl)) return t;
  for (const std::string& n : numbered_)
    if (matchesNumbered(n, path) || matchesNumbered(n, tpl)) return find(n);
  return nullptr;
}

std::string formatTopic(const Topic& t) {
  std::string out = "--- topic\n";
  auto field = [&](const char* key, const std::string& v) {
    if (!v.empty()) out += std::string(key) + ": " + v + "\n";
  };
  auto list = [&](const char* key, const std::vector<std::string>& v) {
    if (v.empty()) return;
    out += std::string(key) + ": [";
    for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + v[i];
    out += "]\n";
  };
  field("id", t.id);
  field("kind", t.kind);
  if (t.param >= 0) field("param", std::to_string(t.param));
  field("type", t.type);
  field("title", t.title);
  field("summary", t.summary);
  field("actions", t.actions);
  field("statusline", t.statusLine);
  list("commands", t.commands);
  field("hint", t.hint);
  list("keywords", t.keywords);
  list("tags", t.tags);
  list("related", t.related);
  list("see", t.see);
  field("since", t.since);
  field("issue", t.issue);
  field("status", t.status);
  out += "---\n";
  if (!t.body.empty()) out += t.body + "\n";
  return out;
}

namespace {
// The topic `id`'s block: [from, end) its text without the blank lines after it, [end, next) those blank lines (next:
// the following "--- topic" line or the file's end). False when the file has no such topic.
bool findBlock(const std::string& text, const std::string& id, size_t& from, size_t& end, size_t& next) {
  std::vector<size_t> starts;
  for (size_t at = 0; at < text.size();) {
    starts.push_back(at);
    const size_t nl = text.find('\n', at);
    at = nl == std::string::npos ? text.size() : nl + 1;
  }
  auto lineAt = [&](size_t i) {
    const size_t a = starts[i], b = i + 1 < starts.size() ? starts[i + 1] : text.size();
    std::string l = text.substr(a, b - a);
    while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
    return l;
  };
  for (size_t i = 0; i < starts.size(); ++i) {
    if (lineAt(i) != kOpen) continue;
    std::string found;
    size_t j = i + 1;
    for (; j < starts.size() && lineAt(j) != kClose && lineAt(j) != kOpen; ++j)
      if (const std::string l = lineAt(j); l.rfind("id:", 0) == 0) found = trim(stripComment(l.substr(3)));
    if (found != id) continue;
    size_t n = j;
    while (n < starts.size() && lineAt(n) != kOpen) ++n;
    from = starts[i];
    next = n < starts.size() ? starts[n] : text.size();
    end = next;
    while (end > from && text[end - 1] == '\n') --end;
    if (end < next) ++end;  // (the block's own last newline)
    return true;
  }
  return false;
}
}  // namespace

std::string putTopic(const std::string& fileText, const std::string& id, const std::string& block) {
  size_t from = 0, end = 0, next = 0;
  if (findBlock(fileText, id, from, end, next)) {
    std::string b = block;
    while (!b.empty() && b.back() == '\n') b.pop_back();
    std::string gap = fileText.substr(end, next - end);  // the blank lines before the next topic, as they were
    return fileText.substr(0, from) + b + "\n" + gap + fileText.substr(next);
  }
  std::string out = fileText;
  if (!out.empty() && out.back() != '\n') out += '\n';
  if (!out.empty()) out += '\n';
  return out + block;
}

namespace {
// a topic's fields as formatTopic writes them, in its order: key -> value ("" when empty)
std::vector<std::pair<std::string, std::string>> topicFields(const Topic& t) {
  auto list = [](const std::vector<std::string>& v) {
    if (v.empty()) return std::string();
    std::string out = "[";
    for (size_t i = 0; i < v.size(); ++i) out += (i ? ", " : "") + v[i];
    return out + "]";
  };
  return {{"id", t.id},          {"kind", t.kind},       {"param", t.param >= 0 ? std::to_string(t.param) : std::string()},
          {"type", t.type},      {"title", t.title},     {"summary", t.summary},
          {"actions", t.actions}, {"statusline", t.statusLine}, {"commands", list(t.commands)},
          {"hint", t.hint},      {"keywords", list(t.keywords)}, {"tags", list(t.tags)},
          {"related", list(t.related)}, {"see", list(t.see)}, {"since", t.since}, {"issue", t.issue},
          {"status", t.status}};
}
}  // namespace

std::string topicBlock(const std::string& fileText, const std::string& id) {
  size_t from = 0, end = 0, next = 0;
  return findBlock(fileText, id, from, end, next) ? fileText.substr(from, end - from) : std::string();
}

std::string formatTopicLike(const Topic& t, const std::string& oldBlock) {
  if (oldBlock.empty()) return formatTopic(t);
  const auto fields = topicFields(t);
  auto order = [&](const std::string& key) {
    for (size_t i = 0; i < fields.size(); ++i)
      if (fields[i].first == key) return static_cast<int>(i);
    return -1;
  };
  auto valueOf = [&](const std::string& key) {
    for (const auto& f : fields)
      if (f.first == key) return f.second;
    return std::string();
  };
  std::vector<std::string> lines;
  {
    std::istringstream in(oldBlock);
    for (std::string l; std::getline(in, l);) lines.push_back(l);
  }
  size_t close = 1;
  while (close < lines.size() && rstrip(lines[close]) != kClose) ++close;
  std::vector<std::string> out{lines.empty() ? std::string(kOpen) : lines[0]};
  std::vector<bool> written(fields.size(), false);
  auto writeUpTo = [&](int limit) {  // new fields that come before `limit` in formatTopic's order
    for (int i = 0; i < limit; ++i)
      if (!written[static_cast<size_t>(i)] && !fields[static_cast<size_t>(i)].second.empty()) {
        bool present = false;
        for (size_t k = 1; k < close; ++k)
          if (lines[k].rfind(fields[static_cast<size_t>(i)].first + ":", 0) == 0) present = true;
        if (!present) out.push_back(fields[static_cast<size_t>(i)].first + ": " + fields[static_cast<size_t>(i)].second), written[static_cast<size_t>(i)] = true;
      }
  };
  for (size_t k = 1; k < close; ++k) {
    const std::string& l = lines[k];
    const size_t colon = l.find(':');
    const std::string key = colon == std::string::npos ? std::string() : l.substr(0, colon);
    const int o = order(key);
    if (o < 0) {  // a comment or anything else: kept
      out.push_back(l);
      continue;
    }
    writeUpTo(o);
    written[static_cast<size_t>(o)] = true;
    const std::string v = valueOf(key);
    if (v.empty()) continue;  // emptied: dropped
    if (trim(stripComment(l.substr(colon + 1))) == v) out.push_back(l);  // unchanged: verbatim
    else out.push_back(key + ": " + v);
  }
  writeUpTo(static_cast<int>(fields.size()));
  out.push_back(close < lines.size() ? lines[close] : std::string(kClose));
  std::string oldBody;
  for (size_t k = close + 1; k < lines.size(); ++k) oldBody += lines[k] + "\n";
  std::string trimmed = oldBody;
  while (!trimmed.empty() && trimmed.back() == '\n') trimmed.pop_back();
  while (!trimmed.empty() && trimmed.front() == '\n') trimmed.erase(trimmed.begin());
  std::string text;
  for (const std::string& l : out) text += l + "\n";
  if (trimmed == t.body) return text + oldBody;
  return text + (t.body.empty() ? std::string() : t.body + "\n");
}

std::vector<std::string> topicChecks(const Topic& t, const TopicSet& ts) {
  std::vector<std::string> out;
  auto chars = [](const std::string& s) {  // UTF-8 characters
    size_t n = 0;
    for (unsigned char c : s) n += (c & 0xC0) != 0x80;
    return n;
  };
  if (chars(trim(t.title)) < 3) out.push_back("The title needs at least 3 characters.");
  if (chars(t.summary) > 90) out.push_back("The summary is " + std::to_string(chars(t.summary)) + " characters; keep it to 90.");  // count-ok: over 90 (a help-authoring check)
  for (size_t i = 0; i + 2 < t.summary.size(); ++i)
    if ((t.summary[i] == '.' || t.summary[i] == '?' || t.summary[i] == '!') && t.summary[i + 1] == ' ' && std::isupper(static_cast<unsigned char>(t.summary[i + 2]))) {
      out.push_back("The summary is more than one sentence.");
      break;
    }
  for (const std::string* text : {&t.summary, &t.actions, &t.body}) {
    bool hit = false;
    for (const char* key : {"Shift+", "Ctrl+", "Alt+", "Cmd+", "Option+"})
      if (const size_t at = text->find(key); at != std::string::npos && at + std::strlen(key) < text->size() &&
                                             std::islower(static_cast<unsigned char>((*text)[at + std::strlen(key)])))
        hit = true;
    if (hit) {
      out.push_back("Write \"click with Shift held\", not \"Shift+click\".");
      break;
    }
  }
  for (size_t p = 0; (p = t.body.find("[[", p)) != std::string::npos;) {
    const size_t e = t.body.find("]]", p);
    if (e == std::string::npos) break;
    const std::string link = t.body.substr(p + 2, e - p - 2);
    if (!ts.find(link) && !ts.own(link)) out.push_back("The link [[" + link + "]] names no topic.");
    p = e + 2;
  }
  return out;
}

std::string pluginParamAlias(const std::string& path, const std::string& pluginType) {
  if (pluginType.empty() || path.rfind("plugin[", 0) == 0) return {};
  const size_t at = path.find("/params/");
  return at == std::string::npos ? std::string() : "plugin[" + pluginType + "]" + path.substr(at);
}

const Topic* TopicSet::ownOrPlugin(const std::string& path, const std::string& pluginType) const {
  if (const Topic* t = own(path)) return t;
  const std::string alias = pluginParamAlias(path, pluginType);
  if (alias.empty()) return nullptr;
  if (const Topic* t = own(alias)) return t;
  const size_t key = alias.rfind('[');  // an option of the parameter: the parameter's topic
  return alias.back() == ']' && key != std::string::npos && key > alias.rfind('/') ? own(alias.substr(0, key)) : nullptr;
}

std::vector<const Topic*> TopicSet::resolve(const std::string& path, const std::string& command, const char* liveType,
                                            const std::string& pluginType) const {
  std::vector<const Topic*> out;
  const Topic* hit = ownOrPlugin(path, pluginType);
  if (!hit && !command.empty()) hit = find("cmd:" + command);
  const std::string tagged = liveType && *liveType ? std::string("type:") + liveType : std::string();
  if (hit) {
    out.push_back(hit);
    if (const Topic* ty = !hit->type.empty() ? find("type:" + hit->type) : !tagged.empty() ? find(tagged) : nullptr) out.push_back(ty);
    return out;
  }
  if (!tagged.empty())  // H7: no topic of its own: how to use the kind of control it is, then where it sits
    if (const Topic* ty = find(tagged)) out.push_back(ty);
  for (std::string p = parentOf(path); !p.empty(); p = parentOf(p)) {
    const Topic* t = find(p);
    if (!t) t = find(templateOf(p));
    if (t) {
      out.push_back(t);
      break;
    }
  }
  return out;
}

namespace {

// Lower case: ASCII, and the capitals of Latin-1 in UTF-8 (U+00C0..U+00DE but the multiplication sign: C3 80..9E
// become C3 A0..BE), so "Übersicht" and "übersicht" are one word.
std::string lower(std::string s) {
  for (size_t i = 0; i < s.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) s[i] = static_cast<char>(std::tolower(c));
    else if (c == 0xC3 && i + 1 < s.size()) {
      const unsigned char d = static_cast<unsigned char>(s[i + 1]);
      if (d >= 0x80 && d <= 0x9E && d != 0x97) s[i + 1] = static_cast<char>(d + 0x20);
      ++i;
    }
  }
  return s;
}

// The words of a text, lower case ("Mixer track: drag" -> mixer, track, drag); camelCase ids split too.
std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> out;
  std::string cur;
  for (size_t i = 0; i <= text.size(); ++i) {
    const unsigned char c = i < text.size() ? static_cast<unsigned char>(text[i]) : ' ';
    const bool part = std::isalnum(c) || c >= 0x80;
    if (part && std::isupper(c) && !cur.empty() && std::islower(static_cast<unsigned char>(cur.back()))) out.push_back(lower(cur)), cur.clear();
    if (part) cur += static_cast<char>(c);
    else if (!cur.empty()) out.push_back(lower(cur)), cur.clear();
  }
  return out;
}

// The search reads the topics' texts where they lie (K-861): words() and lower() for each of them were some twenty small
// copies a topic. The rules are theirs (tests/test_k861_help_search.cpp compares the two).
struct Chars {
  bool part[256], upper[256], small[256];
  unsigned char low[256];
  Chars() {
    for (int c = 0; c < 256; ++c) {
      part[c] = std::isalnum(c) || c >= 0x80;
      upper[c] = std::isupper(c) != 0, small[c] = std::islower(c) != 0;
      low[c] = static_cast<unsigned char>(c < 0x80 ? std::tolower(c) : c);
    }
  }
};

// How many bytes of text[a, b), in lower case, `q` begins with (all of `q`, or all of the text, or up to where they differ).
size_t sameLower(const Chars& ch, const std::string& text, size_t a, size_t b, const std::string& q) {
  size_t n = 0;
  bool second = false;  // the byte after a C3
  for (size_t i = a; i < b && n < q.size(); ++i, ++n) {
    unsigned char c = static_cast<unsigned char>(text[i]);
    if (second) {
      if (c >= 0x80 && c <= 0x9E && c != 0x97) c = static_cast<unsigned char>(c + 0x20);
      second = false;
    } else {
      second = c == 0xC3;
      c = ch.low[c];
    }
    if (c != static_cast<unsigned char>(q[n])) break;
  }
  return n;
}
bool equalsLower(const Chars& ch, const std::string& text, const std::string& q) {
  return text.size() == q.size() && sameLower(ch, text, 0, text.size(), q) == q.size();
}

// 2: a word of the text equals `q`; 1: a word starts with it; 0: none
int wordMatch(const Chars& ch, const std::string& text, const std::string& q) {
  int best = 0;
  const size_t end = text.size();
  for (size_t i = 0; i < end;) {
    if (!ch.part[static_cast<unsigned char>(text[i])]) {
      ++i;
      continue;
    }
    const size_t a = i++;
    for (; i < end; ++i) {
      const unsigned char c = static_cast<unsigned char>(text[i]);
      if (!ch.part[c] || (ch.upper[c] && ch.small[static_cast<unsigned char>(text[i - 1])])) break;
    }
    if (i - a < q.size() || sameLower(ch, text, a, i, q) < q.size()) continue;
    if (i - a == q.size()) return 2;
    best = 1;
  }
  return best;
}

}  // namespace

std::vector<Hit> search(const TopicSet& set, const std::string& query, size_t max, const Translate& tr) {
  std::vector<std::string> plain, tags, cmds, paths;
  {
    std::istringstream in(query);
    for (std::string tok; in >> tok;) {
      if (tok.size() > 1 && tok[0] == '#') tags.push_back(lower(tok.substr(1)));
      else if (tok.size() > 1 && tok[0] == '>') cmds.push_back(lower(tok.substr(1)));
      else if (tok.find('/') != std::string::npos) paths.push_back(tok);
      else for (const std::string& w : words(tok)) plain.push_back(w);
    }
  }
  std::vector<Hit> out;
  if (plain.empty() && tags.empty() && cmds.empty() && paths.empty()) return out;
  static const Chars ch;
  struct Found {
    Hit hit;
    std::string title;  // as shown (translated when `tr` gives one), lower case
  };
  std::vector<Found> found;
  for (const std::string& id : set.ids()) {
    const Topic& t = *set.find(id);
    bool ok = true;
    for (const std::string& g : tags) ok = ok && std::find(t.tags.begin(), t.tags.end(), g) != t.tags.end();
    for (const std::string& p : paths) ok = ok && t.id.compare(0, p.size(), p) == 0;
    int score = 0;
    for (const std::string& c : cmds) {
      const bool isCmd = t.id.compare(0, 4, "cmd:") == 0;
      const std::string cid = isCmd ? lower(t.id.substr(4)) : std::string();
      const bool hit = isCmd && (cid.compare(0, c.size(), c) == 0 || cid.find("." + c) != std::string::npos || wordMatch(ch, t.title, c));
      ok = ok && hit;
      score += 50;
    }
    if (!ok) continue;
    // The interface language's texts, keyed as help.pot keys them, asked for once a word gets that far.
    const std::string trTitle = tr && !t.title.empty() ? tr(t.id, t.title) : std::string();
    std::string trKeys, trSummary;
    std::vector<std::string> trBody;
    bool haveKeys = !tr, haveSummary = !tr, haveBody = !tr;
    const auto inTitle = [&](const std::string& q) {
      const int m = wordMatch(ch, t.title, q);
      return m == 2 ? m : std::max(m, wordMatch(ch, trTitle, q));
    };
    const auto inKeys = [&](const std::string& q) {
      int m = 0;
      for (size_t k = 0; k < t.keywords.size() && m < 2; ++k) m = std::max(m, wordMatch(ch, t.keywords[k], q));
      if (m == 2) return m;
      if (!haveKeys) {
        haveKeys = true;
        std::string line;  // (the keyword line joined by ", ")
        for (const std::string& k : t.keywords) line += (line.empty() ? "" : ", ") + k;
        if (!t.keywords.empty()) trKeys = tr(t.id, line);
      }
      return std::max(m, wordMatch(ch, trKeys, q));
    };
    const auto inSummary = [&](const std::string& q) {
      const int m = wordMatch(ch, t.summary, q);
      if (m == 2) return m;
      if (!haveSummary) {
        haveSummary = true;
        if (!t.summary.empty()) trSummary = tr(t.id, t.summary);
      }
      return std::max(m, wordMatch(ch, trSummary, q));
    };
    const auto inBody = [&](const std::string& q) {
      if (wordMatch(ch, t.body, q)) return true;
      if (!haveBody) {
        haveBody = true;
        for (const std::string& p : t.paragraphs()) trBody.push_back(tr(t.id, p));
      }
      return std::any_of(trBody.begin(), trBody.end(), [&](const std::string& p) { return wordMatch(ch, p, q) != 0; });
    };
    for (const std::string& q : plain) {
      int s = 0;
      if (equalsLower(ch, t.title, q) || equalsLower(ch, trTitle, q)) s = 100;
      else if (const int m = inTitle(q)) s = m == 2 ? 60 : 40;
      else if (const int m2 = inKeys(q)) s = m2 == 2 ? 35 : 25;
      else if (const int m3 = inSummary(q)) s = m3 == 2 ? 15 : 10;
      else if (inBody(q)) s = 4;
      if (s == 0) {
        ok = false;
        break;
      }
      score += s;
    }
    if (!ok) continue;
    if (t.kind == "window") score += 8;  // a window before the controls in it, other things equal
    if (plain.empty()) score += 1;
    found.push_back({{&t, score}, lower(trTitle.empty() ? t.title : trTitle)});
  }
  std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) {
    if (a.hit.score != b.hit.score) return a.hit.score > b.hit.score;
    return a.title < b.title;
  });
  out.reserve(std::min(max, found.size()));
  for (size_t i = 0; i < found.size() && i < max; ++i) out.push_back(found[i].hit);
  return out;
}

}  // namespace gl::gsf::help
