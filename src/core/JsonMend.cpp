#include "JsonMend.h"
#include "Log.h"
#include <atomic>
#include <string_view>

namespace gl {
namespace {
std::atomic<long> tries{0};

// What stands after "name: ", without the comma: '{' or '[' when it goes on in the next lines, 'v' for a whole value,
// 0 for anything else.
char valueKind(std::string_view v) {
  if (v.empty()) return 0;
  if (v == "{" || v == "[") return v[0];
  if (v == "{}" || v == "[]" || v == "true" || v == "false" || v == "null") return 'v';
  if (v[0] == '"') {  // a text: its first unescaped quote mark is its last character
    for (size_t i = 1; i < v.size(); ++i) {
      if (v[i] == '\\') ++i;
      else if (v[i] == '"') return i + 1 == v.size() ? 'v' : 0;
    }
    return 0;
  }
  return v.find_first_not_of("0123456789+-.eE") == std::string_view::npos ? 'v' : 0;
}

std::string_view withoutComma(std::string_view v) {
  if (!v.empty() && v.back() == ',') v.remove_suffix(1);
  return v;
}
}  // namespace

bool jsonMendNames(const std::string& text, std::string& out) {
  out.clear();
  out.reserve(text.size() + 1024);
  std::string open;  // the brackets around this line
  bool begun = false;
  const auto refuse = [&out] { return out.clear(), false; };
  for (size_t at = 0; at < text.size();) {
    const size_t nl = text.find('\n', at);
    if (nl == std::string::npos) return refuse();  // cut off: the writer ends every line
    const std::string_view line(text.data() + at, nl - at);
    at = nl + 1;
    const size_t pad = line.find_first_not_of(' ');
    if (pad == std::string_view::npos) {  // empty lines come after the end only
      if (!begun || !open.empty() || !line.empty()) return refuse();
      out += '\n';
      continue;
    }
    std::string_view rest = line.substr(pad);
    if (begun && open.empty()) return refuse();  // something after the end
    out.append(line, 0, pad);
    if (const std::string_view end = withoutComma(rest); begun && (end == "}" || end == "]")) {
      if (open.back() != (end == "}" ? '{' : '[')) return refuse();
      open.pop_back();
    } else {
      if (begun && open.back() == '{') {  // "name": value
        if (rest[0] != '"') return refuse();
        size_t split = 0;
        for (size_t c = rest.find(": ", 2); c != std::string_view::npos; c = rest.find(": ", c + 1)) {  // (colons are rarer than quote marks)
          const size_t p = c - 1;
          if (rest[p] != '"' || !valueKind(withoutComma(rest.substr(p + 3)))) continue;
          if (split) return refuse();  // two ways to read it
          split = p;
        }
        if (!split) return refuse();
        const std::string name = jsonCompact(Json::makeString(std::string(rest.substr(1, split - 1))));
        out += name;
        out += ": ";
        rest.remove_prefix(split + 3);
      }
      const char kind = valueKind(withoutComma(rest));
      if (!kind) return refuse();
      if (kind != 'v') open += kind;
      begun = true;
    }
    out += rest;
    out += '\n';
  }
  return begun && open.empty() ? true : refuse();
}

bool jsonParseOrMend(const std::string& src, Json& out, const char* what, size_t* errPos, std::string* mended) {
  if (mended) mended->clear();
  if (jsonParse(src, out, errPos)) return true;
  ++tries;
  std::string text;
  Json again;
  if (!jsonMendNames(src, text) || !jsonParse(text, again)) return false;
  out = std::move(again);
  if (mended) *mended = std::move(text);
  logging::warning("app", std::string("the ") + what + " was written by an earlier Gridline with unreadable field names; they were put right while reading it");
  return true;
}

long jsonMendTries() { return tries; }

}  // namespace gl
