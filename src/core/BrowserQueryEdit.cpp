#include "BrowserQueryEdit.h"

#include <cctype>
#include <sstream>

namespace gl::browserq {

std::vector<std::string> tokens(const std::string& q) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false;
  for (char c : q) {
    if (c == '"') quoted = !quoted;
    if (!quoted && std::isspace(static_cast<unsigned char>(c))) {
      if (!cur.empty()) out.push_back(cur), cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

std::string keyOf(const std::string& token) {
  const size_t colon = token.find(':');
  if (colon == std::string::npos || colon == 0) return {};
  std::string k;
  for (size_t i = 0; i < colon; ++i) {
    const char c = token[i];
    if (!std::isalpha(static_cast<unsigned char>(c))) return {};  // "\"a:b\"", "#x:y": not a key
    k += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (k == "tempo") return "bpm";
  if (k == "length" || k == "dur") return "len";
  if (k == "sounds") return "sound";
  if (k == "fit") return "fits";
  if (k == "lufs") return "loud";
  if (k == "tags") return "tag";
  return k;
}

std::string value(const std::string& q, const std::string& key) {
  for (const std::string& t : tokens(q))
    if (keyOf(t) == key) return t.substr(t.find(':') + 1);
  return {};
}

std::string set(const std::string& q, const std::string& key, const std::string& v) {
  std::string out;
  bool placed = false;
  auto add = [&out](const std::string& t) { out += (out.empty() ? "" : " ") + t; };
  for (const std::string& t : tokens(q)) {
    if (keyOf(t) != key) {
      add(t);
    } else if (!placed && !v.empty()) {
      add(key + ":" + v);
      placed = true;
    }
  }
  if (!placed && !v.empty()) add(key + ":" + v);
  return out;
}

namespace {
std::vector<std::string> items(const std::string& v) {
  std::vector<std::string> out;
  std::stringstream ss(v);
  for (std::string w; std::getline(ss, w, ',');)
    if (!w.empty()) out.push_back(w);
  return out;
}
}  // namespace

bool listHas(const std::string& v, const std::string& item) {
  for (const std::string& w : items(v))
    if (w == item) return true;
  return false;
}

std::string listToggle(const std::string& v, const std::string& item) {
  std::string out;
  bool had = false;
  for (const std::string& w : items(v)) {
    if (w == item) {
      had = true;
      continue;
    }
    out += (out.empty() ? "" : ",") + w;
  }
  if (!had) out += (out.empty() ? "" : ",") + item;
  return out;
}

}  // namespace gl::browserq
