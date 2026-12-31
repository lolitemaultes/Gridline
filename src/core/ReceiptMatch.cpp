// Gridline - K-321i: matches as the project keeps them (see ReceiptMatch.h).
#include "ReceiptMatch.h"
#include <cmath>
#include <set>
#include "Json.h"
#include "ReceiptOrigin.h"

namespace gl::receipt {

namespace {
// Seconds to the millisecond, so the same match is the same bytes.
Json ms(double v) { return Json::makeNumber(std::round(v * 1000.0) / 1000.0); }
double num(const Json& j, const char* k) {
  const Json* v = j.find(k);
  return v && v->type == Json::Type::Number ? v->number : 0.0;
}
}  // namespace

std::string matchJson(const MatchRec& m) {
  Json j = Json::makeObject();
  j.object["licensed"] = Json::makeString(m.licensed);
  j.object["name"] = Json::makeString(m.name);
  j.object["a"] = ms(m.a), j.object["b"] = ms(m.b), j.object["qa"] = ms(m.qa), j.object["qb"] = ms(m.qb);
  j.object["semitones"] = Json::makeNumber(std::round(m.semitones * 100.0) / 100.0);
  j.object["scale"] = Json::makeNumber(std::round(m.scale * 10000.0) / 10000.0);
  j.object["score"] = Json::makeNumber(std::round(m.score * 1000.0) / 1000.0);
  j.object["date"] = Json::makeString(m.date);
  j.object["state"] = Json::makeString(m.state);
  return jsonCompact(j);
}

bool matchFromJson(const std::string& json, MatchRec& m) {
  Json j;
  if (!jsonParse(json, j) || j.type != Json::Type::Object) return false;
  m.licensed = j.text("licensed"), m.name = j.text("name"), m.date = j.text("date"), m.state = j.text("state");
  m.a = num(j, "a"), m.b = num(j, "b"), m.qa = num(j, "qa"), m.qb = num(j, "qb");
  m.semitones = num(j, "semitones"), m.scale = num(j, "scale"), m.score = num(j, "score");
  if (m.state.empty()) m.state = "proposed";
  return !m.licensed.empty() && m.b > m.a && m.qb > m.qa;
}

bool proposeMatch(Saved& s, const std::string& fileHash, const MatchRec& m) {
  if (fileHash.empty()) return false;
  MatchRec had;
  if (auto it = s.matches.find(fileHash); it != s.matches.end() && matchFromJson(it->second, had)) {
    if (had.state == "used") return false;
    if (had.state == "rejected" && had.licensed == m.licensed) return false;
  }
  MatchRec p = m;
  p.name = baseName(m.name);  // K-321o: the file's name only, never where it is
  p.state = "proposed";
  s.matches[fileHash] = matchJson(p);
  return true;
}

void useMatch(Saved& s, const std::string& fileHash) {
  MatchRec m;
  auto it = s.matches.find(fileHash);
  if (it == s.matches.end() || !matchFromJson(it->second, m)) return;
  m.state = "used";
  it->second = matchJson(m);
  OriginV2 o;
  o.version = 2;
  o.hash = fileHash;
  o.v1.kind = "match";
  SourceMap sm;
  sm.source = "sha256:" + m.licensed;
  sm.sourceHash = m.licensed;
  sm.sourceName = m.name;
  sm.segs.push_back(Seg{m.qa, m.qb, m.a, m.b});
  o.maps.push_back(sm);
  o.v1 = v1View(o);
  o.v1.kind = "match";
  s.origins[fileHash] = tableOrigin(o);
  s.names[m.licensed] = m.name;
}

void rejectMatch(Saved& s, const std::string& fileHash) {
  MatchRec m;
  auto it = s.matches.find(fileHash);
  if (it == s.matches.end() || !matchFromJson(it->second, m)) return;
  if (m.state == "used") s.origins.erase(fileHash);
  m.state = "rejected";
  it->second = matchJson(m);
}

std::vector<ListenFile> listenCandidates(const Measurement& m, const Saved& s) {
  std::vector<ListenFile> out;
  std::set<std::string> seen;
  for (const FileIn& f : m.files) {
    if (!f.exists || f.hash.empty() || f.derived || !f.trail.empty() || parseName(f.path).tracklib) continue;
    if (auto n = s.names.find(f.hash); n != s.names.end() && parseName(n->second).tracklib) continue;  // (renamed)
    if (s.origins.count(f.hash) || !seen.insert(f.hash).second) continue;
    MatchRec had;
    if (matchOf(s, f.hash, had) && had.state != "rejected") continue;
    out.push_back({f.path, f.hash});
  }
  return out;
}

bool matchOf(const Saved& s, const std::string& fileHash, MatchRec& m) {
  auto it = s.matches.find(fileHash);
  return it != s.matches.end() && matchFromJson(it->second, m);
}

}  // namespace gl::receipt
