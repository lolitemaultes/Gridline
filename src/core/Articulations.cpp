#include "Articulations.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include "Document.h"
#include "Json.h"
#include "Project.h"
#include "SfzMap.h"

namespace gl::arts {
namespace {
constexpr Rgb kColors[] = {0x6FA8DC, 0xE0A458, 0x8CC26A, 0xD9738A, 0xA98BD9, 0x5FBFB3, 0xD4C24F, 0xC98A62, 0x8FA3B8, 0xC77FC0};
constexpr size_t kColorCount = sizeof(kColors) / sizeof(kColors[0]);

int nextId(const Map& map) {
  int id = 0;
  for (const auto& a : map) id = std::max(id, a.id);
  return id + 1;
}
const char* const kFormat = "gridline-articulation-map";
}  // namespace

bool sameSwitch(const Articulation& a, const Articulation& b) {
  return a.kind == b.kind && a.number == b.number && (a.kind != ArtSwitch::Controller || a.value == b.value);
}

bool switchTaken(const Map& map, size_t i) {
  for (size_t k = 0; k < map.size(); ++k)
    if (k != i && sameSwitch(map[k], map[i])) return true;
  return false;
}

std::string switchText(const Articulation& a) {
  if (a.kind == ArtSwitch::Controller) return "CC " + std::to_string(a.number) + " = " + std::to_string(a.value);
  if (a.kind == ArtSwitch::Program) return "Program " + std::to_string(a.number);
  static const char* const kNames[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  return std::string("Key ") + kNames[a.number % 12] + std::to_string(a.number / 12 - 1) + " (" + std::to_string(a.number) + ")";
}

Articulation fresh(const Song& s, ObjectId channel) {
  Articulation a;
  const Channel* c = s.channel(channel);
  if (!c) return a;
  a.id = nextId(c->articulations);
  for (const auto& p : s.patterns)
    if (auto it = p.notes.find(channel); it != p.notes.end())
      for (const auto& n : it->second) a.id = std::max(a.id, n.articulation + 1);
  a.color = kColors[c->articulations.size() % kColorCount];
  if (!c->articulations.empty()) {
    const Articulation& last = c->articulations.back();
    a.kind = last.kind, a.number = last.number, a.value = last.value;
    int& v = a.kind == ArtSwitch::Controller ? a.value : a.number;
    v = std::min(v + 1, 127);
  }
  return a;
}

bool edit(Document& d, ObjectId channel, const std::string& label, const Map& map, uint64_t mergeKey) {
  const Channel* c = d.song().channel(channel);
  if (!c || c->articulations == map) return false;
  std::set<int> gone;
  for (const auto& a : c->articulations) gone.insert(a.id);
  for (const auto& a : map) gone.erase(a.id);
  if (gone.empty()) return d.editChannel(channel, label, [&](Channel& x) { x.articulations = map; }, mergeKey);
  d.beginGroup(label);
  d.editChannel(channel, label, [&](Channel& x) { x.articulations = map; });
  std::vector<std::pair<ObjectId, std::vector<Note>>> changed;
  for (const auto& p : d.song().patterns) {
    auto it = p.notes.find(channel);
    if (it == p.notes.end()) continue;
    std::vector<Note> ns = it->second;
    for (auto& n : ns)
      if (gone.count(n.articulation)) n.articulation = 0;
    if (!(ns == it->second)) changed.emplace_back(p.id, std::move(ns));
  }
  for (auto& [pid, ns] : changed) d.setNotes(pid, channel, std::move(ns), label);
  d.endGroup();
  return true;
}

void carry(std::vector<Note>& notes, const Map& from, const Map& to) {
  if (from == to) return;
  for (auto& n : notes) {
    const int i = articulationIndex(from, n.articulation);
    n.articulation = 0;
    if (i < 0) continue;
    const Articulation& was = from[static_cast<size_t>(i)];
    int best = 0;  // its own entry, then one of its name, then its own under another name
    for (const auto& a : to) {
      const int fits = a.name == was.name ? (a.id == was.id ? 3 : 2) : a.id == was.id && sameSwitch(a, was) ? 1 : 0;
      if (fits > best) best = fits, n.articulation = a.id;
    }
  }
}

Map adopt(const Map& loaded, const Map& current) {
  Map out = loaded;
  std::set<int> used;
  int next = std::max(nextId(loaded), nextId(current));
  for (auto& a : out) {
    a.id = 0;
    for (const auto& c : current)
      if (c.name == a.name && !used.count(c.id)) {
        a.id = c.id;
        break;
      }
    if (!a.id) a.id = next++;
    used.insert(a.id);
  }
  return out;
}

Map fromSfz(const sfz::Instrument& ins) {
  std::set<int> keys;
  for (const auto& [k, name] : ins.swLabels) keys.insert(k);
  for (const auto& r : ins.regions) {
    if (r.swLast >= 0) keys.insert(r.swLast);
    if (r.swLolast >= 0) keys.insert(r.swLolast);
  }
  Map map;
  auto add = [&](int key) {
    if (key < 0 || key > 127 || map.size() >= static_cast<size_t>(kMaxArticulations)) return;
    Articulation a;
    a.id = nextId(map);
    a.number = key;
    a.color = kColors[map.size() % kColorCount];
    auto it = ins.swLabels.find(key);
    a.name = it != ins.swLabels.end() && !it->second.empty() ? it->second : switchText(a);
    map.push_back(std::move(a));
  };
  if (keys.count(ins.swDefault)) add(ins.swDefault);
  for (int k : keys)
    if (k != ins.swDefault) add(k);
  return map;
}

bool saveMap(const std::string& presetRoot, const Map& map, const std::string& relName) {
  if (map.empty() || relName.empty()) return false;
  const std::filesystem::path file = std::filesystem::path(presetRoot) / "articulations" / (relName + ".json");
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  Json j = Json::makeObject();
  j.object["format"] = Json::makeString(kFormat);
  j.object["articulations"] = articulationsToJson(map);
  return writeFileAtomic(file.string(), jsonStringify(j) + "\n");
}

bool loadMap(const std::string& file, Map& out) {
  std::ifstream f(std::filesystem::path(file), std::ios::binary);
  std::stringstream text;
  text << f.rdbuf();
  Json j;
  if (!f || !jsonParse(text.str(), j) || j.text("format") != kFormat) return false;
  out = articulationsFromJson(j.find("articulations"));
  return !out.empty();
}

}  // namespace gl::arts
