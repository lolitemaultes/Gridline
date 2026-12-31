#include "SongParts.h"
#include <algorithm>

namespace gl::songparts {
namespace {

struct Part {
  const char* key;
  const char* name;
  bool (*used)(const Song&);
};
const Part kParts[] = {
    {"noteWords", "Words on notes",
     [](const Song& s) {  // K-603
       if (!s.ownWords.empty()) return true;
       for (const Pattern& p : s.patterns)
         for (const auto& [channel, notes] : p.notes)
           if (std::any_of(notes.begin(), notes.end(), [](const Note& n) { return !n.word.empty() || n.word.goesOn; })) return true;
       return false;
     }},
};

// A name from a file is shown to people: one line of plain text, not longer than a short phrase.
std::string shown(const std::string& in) {
  std::string out;
  for (const char c : in)
    if (static_cast<unsigned char>(c) >= 32 && c != 127) out += c;
  if (out.size() > 60) {
    size_t n = 60;
    while (n > 0 && (static_cast<unsigned char>(out[n]) & 0xC0) == 0x80) --n;  // (never half a letter)
    out.resize(n);
  }
  return out;
}

}  // namespace

void write(const Song& s, Json& j) {
  Json list = Json::makeArray();
  const auto add = [&list](const std::string& key, const std::string& name) {
    Json e = Json::makeObject();
    e.object["part"] = Json::makeString(key);
    e.object["name"] = Json::makeString(name);
    list.array.push_back(std::move(e));
  };
  for (const Part& p : kParts)
    if (p.used(s)) add(p.key, p.name);
  for (const auto& u : s.unknownParts) add(u.key, u.name);
  if (!list.array.empty()) j.object["uses"] = std::move(list);
}

void read(const Json& j, Song& s) {
  s.unknownParts.clear();
  const Json* list = j.find("uses");
  if (!list || !list->is(Json::Type::Array)) return;
  for (const Json& e : list->array) {
    if (!e.is(Json::Type::Object) || s.unknownParts.size() >= 16) continue;
    const std::string key = shown(e.text("part")), name = shown(e.text("name"));
    if (key.empty() || std::any_of(std::begin(kParts), std::end(kParts), [&](const Part& p) { return key == p.key; })) continue;
    if (std::any_of(s.unknownParts.begin(), s.unknownParts.end(), [&](const Song::UnknownPart& u) { return u.key == key; })) continue;
    s.unknownParts.push_back({key, name.empty() ? key : name});
  }
}

std::string names(const Song& s) {
  std::string out;
  for (const auto& u : s.unknownParts) out += (out.empty() ? "" : ", ") + u.name;
  return out;
}

}  // namespace gl::songparts
