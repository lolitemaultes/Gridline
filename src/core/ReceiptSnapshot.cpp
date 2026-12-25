// Gridline - K-321j: Track Receipt versions (see ReceiptSnapshot.h).
#include "ReceiptSnapshot.h"
#include "GridlineVersion.h"
#include <algorithm>
#include <cmath>
#include <ctime>
#include <map>
#include <set>
#include "Json.h"
#include "Sha256.h"

namespace gl::receipt {

namespace {

int64_t ms(double seconds) { return static_cast<int64_t>(std::llround(seconds * 1000.0)); }

// A share as text with at most two decimals and no trailing zeros ("12.5"), from hundredths.
std::string shareText(double share) {
  if (share < 0) return "";
  const int64_t h = static_cast<int64_t>(std::llround(share * 100.0));
  std::string t = std::to_string(h / 100);
  if (const int64_t f = h % 100; f != 0) {
    t += '.';
    t += static_cast<char>('0' + f / 10);
    if (f % 10) t += static_cast<char>('0' + f % 10);
  }
  return t;
}

Json num(int64_t v) { return Json::makeNumber(static_cast<double>(v)); }
Json str(const std::string& v) { return Json::makeString(v); }
Json flag(bool v) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = v;
  return j;
}
Json pairs(const std::vector<std::pair<int64_t, int64_t>>& v) {
  Json a = Json::makeArray();
  for (const auto& [x, y] : v) {
    Json p = Json::makeArray();
    p.array.push_back(num(x)), p.array.push_back(num(y));
    a.array.push_back(p);
  }
  return a;
}

Json toTree(const Snapshot& s) {
  Json j = Json::makeObject();
  j.object["receiptSnapshot"] = num(kSnapshotVersion);
  j.object["id"] = str(s.id), j.object["date"] = str(s.date), j.object["app"] = str(s.app);
  j.object["project"] = str(s.project), j.object["mode"] = str(s.mode);
  Json songs = Json::makeArray();
  for (const SnapSong& g : s.songs) {
    Json o = Json::makeObject();
    o.object["key"] = str(g.key), o.object["artist"] = str(g.artist), o.object["title"] = str(g.title);
    o.object["usedMs"] = num(g.usedMs), o.object["playsMs"] = num(g.playsMs);
    if (g.heardMs >= 0) o.object["heardMs"] = num(g.heardMs);
    o.object["tier"] = num(g.tier), o.object["over"] = flag(g.over);
    o.object["share"] = str(g.share), o.object["category"] = str(g.category), o.object["fee"] = str(g.fee), o.object["basis"] = str(g.basis);
    Json tl = Json::makeArray();
    for (const SnapTimeline& t : g.timelines) {
      Json x = Json::makeObject();
      x.object["part"] = num(t.part), x.object["usedMs"] = num(t.usedMs), x.object["ranges"] = pairs(t.ranges);
      tl.array.push_back(x);
    }
    o.object["timelines"] = tl;
    songs.array.push_back(o);
  }
  j.object["songs"] = songs;
  Json files = Json::makeArray();
  for (const SnapFile& f : s.files) {
    Json o = Json::makeObject();
    o.object["name"] = str(f.name), o.object["sha256"] = str(f.sha256), o.object["song"] = str(f.song);
    o.object["ticked"] = flag(f.ticked), o.object["derived"] = flag(f.derived);
    Json u = Json::makeObject();
    u.object["measured"] = num(f.measured), u.object["notMeasured"] = num(f.notMeasured), u.object["entered"] = num(f.entered);
    o.object["uses"] = u;
    files.array.push_back(o);
  }
  j.object["files"] = files;
  return j;
}

std::string text(const Json* j) { return j && j->type == Json::Type::String ? j->str : std::string(); }
int64_t integer(const Json* j, int64_t def = 0) { return j && j->type == Json::Type::Number ? static_cast<int64_t>(std::llround(j->number)) : def; }
bool boolean(const Json* j) { return j && j->type == Json::Type::Bool && j->boolean; }
std::vector<std::pair<int64_t, int64_t>> pairsOf(const Json* j) {
  std::vector<std::pair<int64_t, int64_t>> v;
  if (!j || j->type != Json::Type::Array) return v;
  for (const Json& p : j->array)
    if (p.type == Json::Type::Array && p.array.size() == 2) v.emplace_back(integer(&p.array[0]), integer(&p.array[1]));
  return v;
}

std::string idOf(const Snapshot& s) {
  Snapshot c = s;
  c.id.clear();
  const std::string body = jsonCompact(toTree(c));
  return sha256Hex(body.data(), body.size()).substr(0, 16);
}

// A version holds no paths: the key of a song that is one file on its own ("file:<path>", kOwnSong)
// becomes "file:sha256:<hash>" ("file:<name>" where the hash is not known; " (2)" and so on for the same
// file counted on its own twice). The file is the one whose song that is and whose name the path ends in.
void keysWithoutPaths(Snapshot& s) {
  std::map<std::string, std::string> to;
  std::set<std::string> used;
  const std::string own = kOwnSong;
  const auto name = [&](const std::string& key) {
    if (key.rfind(own, 0) != 0 || to.count(key)) return;
    const std::string rest = key.substr(own.size());
    std::string now = own + baseName(rest);
    if (rest.rfind("sha256:", 0) != 0)
      for (const SnapFile& f : s.files)
        if (f.song == key && f.name == baseName(rest) && !f.sha256.empty()) {
          now = own + "sha256:" + f.sha256;
          break;
        }
    std::string k = now;
    for (int n = 2; !used.insert(k).second; ++n) k = now + " (" + std::to_string(n) + ")";
    to[key] = k;
  };
  for (const SnapSong& g : s.songs) name(g.key);
  for (const SnapFile& f : s.files) name(f.song);
  if (to.empty()) return;
  for (SnapSong& g : s.songs)
    if (auto it = to.find(g.key); it != to.end()) g.key = it->second;
  for (SnapFile& f : s.files)
    if (auto it = to.find(f.song); it != to.end()) f.song = it->second;
}

}  // namespace

Snapshot snapshotOf(const Report& r, const std::string& date, const std::string& app) {
  Snapshot s;
  s.date = date;
  s.app = app.empty() ? std::string(GRIDLINE_VERSION) : app;
  s.project = r.project;
  s.mode = r.mode;
  for (const SongRow& sr : r.songs) {
    SnapSong g;
    g.key = sr.key, g.artist = sr.artist, g.title = sr.title;
    g.usedMs = ms(sr.seconds), g.playsMs = ms(sr.playSeconds);
    bool heard = false;
    double heardSeconds = 0;
    for (const Timeline& t : sr.timelines)
      if (t.heardKnown) heard = true, heardSeconds += t.heardSeconds;
    g.heardMs = heard ? ms(heardSeconds) : -1;
    g.tier = sr.tier, g.over = sr.over;
    g.share = shareText(sr.share);
    g.category = sr.fields.category, g.fee = sr.fields.fee, g.basis = sr.fields.basis;
    for (const Timeline& t : sr.timelines) {
      SnapTimeline x;
      x.part = t.part, x.usedMs = ms(t.seconds);
      for (const Range& rg : t.used) x.ranges.emplace_back(ms(rg.a), ms(rg.b));
      g.timelines.push_back(std::move(x));
    }
    s.songs.push_back(std::move(g));
  }
  for (const FileRow& fr : r.files) {
    SnapFile f;
    f.name = fr.name, f.sha256 = fr.hash, f.song = fr.song;
    f.ticked = fr.ticked, f.derived = fr.derived;
    for (const Use& u : fr.uses) {
      if (u.source == Use::Source::Measured) ++f.measured;
      else if (u.source == Use::Source::NotMeasured) ++f.notMeasured;
      else ++f.entered;
    }
    s.files.push_back(std::move(f));
  }
  keysWithoutPaths(s);
  s.id = idOf(s);
  return s;
}

std::string toJson(const Snapshot& s, bool indented) { return indented ? jsonStringify(toTree(s), 2) + "\n" : jsonCompact(toTree(s)); }

bool fromJson(const std::string& json, Snapshot& out, std::string* err) {
  auto fail = [&](const char* why) {
    if (err) *err = why;
    return false;
  };
  Json j;
  if (!jsonParse(json, j) || j.type != Json::Type::Object) return fail("not a Track Receipt version (not JSON)");
  const Json* v = j.find("receiptSnapshot");
  if (!v || v->type != Json::Type::Number) return fail("not a Track Receipt version");
  if (integer(v) > kSnapshotVersion) return fail("made by a newer Gridline");
  Snapshot s;
  s.id = text(j.find("id")), s.date = text(j.find("date")), s.app = text(j.find("app"));
  s.project = text(j.find("project")), s.mode = text(j.find("mode"));
  if (const Json* a = j.find("songs"); a && a->type == Json::Type::Array)
    for (const Json& o : a->array) {
      if (o.type != Json::Type::Object) continue;
      SnapSong g;
      g.key = text(o.find("key")), g.artist = text(o.find("artist")), g.title = text(o.find("title"));
      g.usedMs = integer(o.find("usedMs")), g.playsMs = integer(o.find("playsMs")), g.heardMs = integer(o.find("heardMs"), -1);
      g.tier = static_cast<int>(integer(o.find("tier"))), g.over = boolean(o.find("over"));
      g.share = text(o.find("share")), g.category = text(o.find("category")), g.fee = text(o.find("fee")), g.basis = text(o.find("basis"));
      if (const Json* tl = o.find("timelines"); tl && tl->type == Json::Type::Array)
        for (const Json& x : tl->array) {
          SnapTimeline t;
          t.part = static_cast<int>(integer(x.find("part"))), t.usedMs = integer(x.find("usedMs")), t.ranges = pairsOf(x.find("ranges"));
          g.timelines.push_back(std::move(t));
        }
      s.songs.push_back(std::move(g));
    }
  if (const Json* a = j.find("files"); a && a->type == Json::Type::Array)
    for (const Json& o : a->array) {
      if (o.type != Json::Type::Object) continue;
      SnapFile f;
      f.name = text(o.find("name")), f.sha256 = text(o.find("sha256")), f.song = text(o.find("song"));
      f.ticked = boolean(o.find("ticked")), f.derived = boolean(o.find("derived"));
      if (const Json* u = o.find("uses")) {
        f.measured = static_cast<int>(integer(u->find("measured"))), f.notMeasured = static_cast<int>(integer(u->find("notMeasured")));
        f.entered = static_cast<int>(integer(u->find("entered")));
      }
      s.files.push_back(std::move(f));
    }
  keysWithoutPaths(s);
  if (s.id.empty()) s.id = idOf(s);
  out = std::move(s);
  return true;
}

std::string jsonFileName(const std::string& projectName) { return (projectName.empty() ? std::string("untitled") : projectName) + "_trackreceipt.json"; }

std::string nowDate() {
  const std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char b[32];
  std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S", &tm);
  return b;
}

int keepSnapshot(Saved& s, const Snapshot& snap) {
  for (const std::string& t : s.snapshots) {
    Snapshot k;
    if (fromJson(t, k) && k.id == snap.id) return 0;
  }
  s.snapshots.push_back(toJson(snap));
  int dropped = 0;
  auto bytes = [&]() {
    size_t n = 0;
    for (const std::string& t : s.snapshots) n += t.size();
    return n;
  };
  while (s.snapshots.size() > 1 && (s.snapshots.size() > kKeepCount || bytes() > kKeepBytes)) {
    s.snapshots.erase(s.snapshots.begin());
    ++dropped;
  }
  return dropped;
}

std::vector<Snapshot> keptSnapshots(const Saved& s) {
  std::vector<Snapshot> v;
  std::set<std::string> ids;
  for (const std::string& t : s.snapshots) {
    Snapshot k;
    if (fromJson(t, k) && ids.insert(k.id).second) v.push_back(std::move(k));
  }
  std::stable_sort(v.begin(), v.end(), [](const Snapshot& a, const Snapshot& b) { return a.date != b.date ? a.date < b.date : a.id < b.id; });
  return v;
}

std::vector<std::pair<int64_t, int64_t>> minus(const std::vector<std::pair<int64_t, int64_t>>& x,
                                               const std::vector<std::pair<int64_t, int64_t>>& y) {
  std::vector<std::pair<int64_t, int64_t>> out;
  size_t j = 0;
  for (auto [a, b] : x) {
    while (j < y.size() && y[j].second <= a) ++j;
    for (size_t k = j; k < y.size() && y[k].first < b; ++k) {
      if (y[k].first > a) out.emplace_back(a, y[k].first);
      a = std::max(a, y[k].second);
      if (a >= b) break;
    }
    if (a < b) out.emplace_back(a, b);
  }
  return out;
}

Diff diff(const Snapshot& a, const Snapshot& b) {
  Diff d;
  std::map<std::string, const SnapSong*> before;
  for (const SnapSong& g : a.songs) before[g.key] = &g;
  std::set<std::string> seen;
  for (const SnapSong& g : b.songs) {
    seen.insert(g.key);
    SongDiff sd;
    sd.key = g.key, sd.title = g.title, sd.b = g;
    auto it = before.find(g.key);
    if (it == before.end()) {
      sd.change = Change::Added;
      d.songs.push_back(std::move(sd));
      continue;
    }
    const SnapSong& o = *it->second;
    sd.a = o;
    sd.figure = o.usedMs != g.usedMs || o.heardMs != g.heardMs || o.playsMs != g.playsMs;
    sd.tier = o.tier != g.tier || o.over != g.over;
    sd.share = o.share != g.share, sd.category = o.category != g.category, sd.fee = o.fee != g.fee, sd.basis = o.basis != g.basis;
    std::map<int, const SnapTimeline*> tlBefore;
    for (const SnapTimeline& t : o.timelines) tlBefore[t.part] = &t;
    std::set<int> parts;
    for (const SnapTimeline& t : g.timelines) parts.insert(t.part);
    for (const SnapTimeline& t : o.timelines) parts.insert(t.part);
    for (int p : parts) {
      static const SnapTimeline none;
      const SnapTimeline* tb = &none;
      for (const SnapTimeline& t : g.timelines)
        if (t.part == p) tb = &t;
      const SnapTimeline* ta = tlBefore.count(p) ? tlBefore[p] : &none;
      SongDiff::Ranges rr;
      rr.part = p, rr.added = minus(tb->ranges, ta->ranges), rr.removed = minus(ta->ranges, tb->ranges);
      if (!rr.added.empty() || !rr.removed.empty()) sd.ranges.push_back(std::move(rr));
    }
    if (sd.figure || sd.tier || sd.share || sd.category || sd.fee || sd.basis || !sd.ranges.empty()) d.songs.push_back(std::move(sd));
  }
  for (const SnapSong& g : a.songs)
    if (!seen.count(g.key)) {
      SongDiff sd;
      sd.change = Change::Removed, sd.key = g.key, sd.title = g.title, sd.a = g;
      d.songs.push_back(std::move(sd));
    }
  // A file moved out of a song that was one file on its own: the song by its title (its key is a hash).
  const auto songName = [&](const std::string& key) {
    auto it = before.find(key);
    return key.rfind(kOwnSong, 0) == 0 && it != before.end() ? it->second->title : key;
  };
  // Files: by hash where both know it, else by name.
  auto keyOf = [](const SnapFile& f) { return f.sha256.empty() ? "name:" + f.name : f.sha256; };
  std::map<std::string, const SnapFile*> fa;
  for (const SnapFile& f : a.files) fa[keyOf(f)] = &f;
  std::set<std::string> fseen;
  for (const SnapFile& f : b.files) {
    const std::string k = keyOf(f);
    fseen.insert(k);
    FileDiff fd;
    fd.name = f.name, fd.sha256 = f.sha256;
    auto it = fa.find(k);
    if (it == fa.end()) {
      fd.change = Change::Added;
      d.files.push_back(std::move(fd));
      continue;
    }
    fd.renamed = it->second->name != f.name;
    fd.moved = it->second->song != f.song;
    if (fd.renamed || fd.moved) {
      fd.before = fd.renamed ? it->second->name : songName(it->second->song);
      d.files.push_back(std::move(fd));
    }
  }
  for (const SnapFile& f : a.files)
    if (!fseen.count(keyOf(f))) {
      FileDiff fd;
      fd.change = Change::Removed, fd.name = f.name, fd.sha256 = f.sha256;
      d.files.push_back(std::move(fd));
    }
  return d;
}

TierCross tierCross(const SongDiff& d) {
  TierCross t;
  if (d.change != Change::Changed || !d.tier) return t;
  const int a = d.a.over ? 1000 : d.a.tier, b = d.b.over ? 1000 : d.b.tier;
  if (a == b || b <= 0) return t;
  if (d.b.over) {
    t.kind = TierCross::Over, t.over = 60;
  } else if (b > a) {
    t.kind = TierCross::Up, t.over = a, t.tier = b;
  } else {
    t.kind = TierCross::Down, t.over = b, t.tier = b;
  }
  return t;
}

}  // namespace gl::receipt
