// Gridline — K-478 L5: the library over MCP. browse takes the new filters (type, shot, key, bpm, length,
// tone, loud, root, fits_song / fits_min, like) and returns the library's facts (sound, shot, root, tone,
// lufs, peak, where the key and tempo came from) and, with fits_song, the fit, its move and why;
// similar_samples ranks a library file's neighbours (inside the library's folders only); library_status
// reports what the indexer knows. Headless they say they need the app. Every tool keeps a description,
// a schema and a help topic. The bridge is the app's own shared half (mcp::librarySearch, librarySimilar,
// libraryStatus) over an index filled in the test; the files are empty stand-ins in a temp folder.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>
#include "../Check.h"
#include "../fixtures/TestSong.h"
#include "core/BrowserIndex.h"
#include "core/Document.h"
#include "core/LibraryFit.h"
#include "core/Mcp.h"
#include "core/ProjectScript.h"
#include "core/SoundFacts.h"

using namespace gl;
using namespace gl::mcp;
namespace fs = std::filesystem;

namespace {

Json parseJ(const std::string& s) {
  Json j;
  parse(s, j);
  return j;
}

struct Fixture {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  int nextId = 1;
  Fixture() {
    doc.reset(makeTestSong());
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k478")}})}}));
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json call(const std::string& tool, const std::string& args) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", parseJ(args)}}));
    if (const Json* res = r.find("result")) return *res;
    return r;
  }
  static bool isError(const Json& res) { return !res.find("result") && (res.find("error") || (res.find("isError") && res.find("isError")->boolean)); }
  static Json data(const Json& res) { return res.find("structuredContent") ? *res.find("structuredContent") : Json(); }
  static std::string text(const Json& res) {
    if (const Json* e = res.find("error")) return e->text("message");
    const Json* c = res.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : std::string();
  }
};

// The "files" list of a result (an empty list when it has none: a refused call).
Json filesOf(const Json& res) {
  const Json d = res.find("structuredContent") ? *res.find("structuredContent") : Json();
  return d.find("files") ? *d.find("files") : Json::makeArray();
}

// A path as JSON text, quotes included (Windows: its backslashes escaped).
std::string quoted(const std::string& path) { return dump(jstr(path)); }

std::vector<std::string> names(const Json& files) {
  std::vector<std::string> v;
  for (const Json& f : files.array) {
    const std::string p = f.text("path");
    v.push_back(p.substr(p.find_last_of("/\\") + 1));
  }
  return v;
}
std::string joined(const std::vector<std::string>& v) {
  std::string s;
  for (const auto& x : v) s += (s.empty() ? "" : " ") + x;
  return s;
}
bool has(const std::vector<std::string>& v, const std::string& x) {
  for (const auto& y : v)
    if (y == x) return true;
  return false;
}

struct Lib {
  fs::path dir;
  browse::Index ix;
  void add(const std::string& rel, const char* type, sound::Shot shot, float tone, float lufs, int root, uint16_t pcMask, double bpm, int key,
           bool minor, int8_t likeBase, bool heard = false) {
    const fs::path p = dir / rel;
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "stand-in";
    browse::FileMeta m;
    m.path = p.string();
    m.kind = browse::kindOf(m.path);
    m.analysed = true;
    m.seconds = shot == sound::Shot::Loop ? 8.0 : 0.5;
    m.rate = 44100;
    m.bpm = bpm;
    m.key = key;
    m.minor = minor;
    m.keyHeard = heard;
    m.bpmHeard = heard;
    m.sound = type;
    m.type = type;
    m.typeConf = 0.85f;
    m.factsVersion = sound::kFactsVersion;
    m.shot = shot;
    m.tone = tone;
    m.lufs = lufs;
    m.peakDb = lufs + 9;
    m.root = root;
    m.pcMask = pcMask;
    m.hasLike = true;
    for (size_t i = 0; i < m.like.size(); ++i) m.like[i] = static_cast<int8_t>(likeBase + static_cast<int>(i % 3));
    ix.put(m);
  }
};

}  // namespace

int main() {
  // 1. The tools and the browse schema.
  {
    Fixture f;
    Json list = f.rpc("tools/list");
    std::set<std::string> tools;
    const Json* browseSchema = nullptr;
    for (const auto& t : list.find("result")->find("tools")->array) {
      tools.insert(t.text("name"));
      if (t.text("name") == "browse") browseSchema = t.find("inputSchema");
    }
    expect(tools.count("similar_samples") && tools.count("library_status"), "tools: similar_samples and library_status exist");
    bool allProps = browseSchema && browseSchema->find("properties");
    for (const char* p : {"type", "shot", "key", "bpm", "length", "tone", "loud", "root", "fits_song", "fits_min", "like"})
      allProps = allProps && browseSchema->find("properties")->find(p);
    expect(allProps, "tools: browse takes the new filters");
    bool helped = true;
    for (const char* t : {"browse", "similar_samples", "library_status"}) {
      Json h = f.rpc("tools/call", jobj({{"name", jstr("help")}, {"arguments", jobj({{"topic", jstr(t)}})}}));
      helped = helped && h.find("result") && !Fixture::isError(*h.find("result"));
    }
    expect(helped, "tools: each has a help topic");
    expect(Fixture::isError(f.call("similar_samples", "{\"path\": \"kick.wav\"}")), "headless: similar_samples says it needs the app");
    expect(Fixture::isError(f.call("library_status", "{}")), "headless: library_status says it needs the app");
  }

  // 2. With the app's bridge over a library.
  Lib lib;
  lib.dir = fs::temp_directory_path() /
             ("gl_k478_mcp_" + std::to_string(static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count() % 1000000007)));
  fs::remove_all(lib.dir);
  using S = sound::Shot;
  const uint16_t cMaj = sound::scaleMask(0, false), aMin = sound::scaleMask(9, true), ebMaj = sound::scaleMask(3, false);
  lib.add("Pack A/Kicks/kick_punch.wav", "kick", S::OneShot, 0.15f, -9, -1, 0, 0, -1, false, 10);
  lib.add("Pack A/Kicks/kick_round.wav", "kick", S::OneShot, 0.12f, -10, -1, 0, 0, -1, false, 11);
  lib.add("Pack B/Kicks/kick_far.wav", "kick", S::OneShot, 0.30f, -12, -1, 0, 0, -1, false, 13);
  lib.add("Pack A/Hats/hat_tick.wav", "hat", S::OneShot, 0.92f, -18, -1, 0, 0, -1, false, 90);
  lib.add("Pack A/Loops/drums_120.wav", "drums", S::Loop, 0.50f, -11, -1, 0, 120, -1, false, 40);
  lib.add("Pack A/Loops/keys_Am_124.wav", "chords", S::Loop, 0.45f, -15, -1, aMin, 124, 9, true, 60);
  lib.add("Pack A/Loops/keys_Eb_120.wav", "chords", S::Loop, 0.40f, -16, -1, ebMaj, 120, 3, false, 61, true);
  lib.add("Pack A/Loops/keys_C_90.wav", "chords", S::Loop, 0.42f, -14, -1, cMaj, 90, 0, false, 62);
  lib.add("Pack A/Bass/sub_808_C2.wav", "808", S::OneShot, 0.05f, -8, 36, 1u << 0, 0, 0, false, 20);
  lib.add("Pack A/Vox/vox_Bb3.wav", "vocal", S::OneShot, 0.62f, -14, 58, 1u << 10, 0, 10, false, 70);
  const std::string root = lib.dir.string();

  Fixture f;
  f.env.app.libraryRoots = [&] { return std::vector<std::string>{root}; };
  f.env.app.browse = [&](const std::string& q, size_t limit) { return librarySearch(lib.ix, q, limit); };
  f.env.app.similar = [&](const std::string& p, size_t n, bool pack, bool any) { return librarySimilar(lib.ix, p, n, pack, any); };
  f.env.app.libraryStatus = [&] { return libraryStatus(lib.ix, {root}); };

  // 2a. Filters and fields.
  {
    Json r = f.call("browse", "{\"type\": \"kick\"}");
    const Json files = filesOf(r);
    expect(!Fixture::isError(r) && names(files).size() == 3, ("browse: type:kick finds the three kicks: " + joined(names(files))).c_str());
    const Json k = files.array.empty() ? Json() : files.array[0];
    expect(k.text("sound") == "kick" && k.find("sound_conf") && k.text("shot") == "oneshot" && k.find("tone") && k.find("lufs") && k.find("peak"),
           "browse: a file carries sound, sound_conf, shot, tone, lufs and peak");
    expect(!k.find("root") && !k.find("fit"), "browse: no root for a kick, no fit without fits_song");

    auto list = [&](const std::string& args) {
      Json res = f.call("browse", args);
      if (Fixture::isError(res)) return std::string("ERROR ") + Fixture::text(res);
      return joined(names(filesOf(res)));
    };
    expect(list("{\"tone\": \"dark\", \"shot\": \"oneshot\"}") == "kick_far.wav kick_punch.wav kick_round.wav sub_808_C2.wav",
           ("browse: tone + shot: " + list("{\"tone\": \"dark\", \"shot\": \"oneshot\"}")).c_str());
    expect(list("{\"key\": \"Am\", \"bpm\": \"120-130\"}") == "keys_Am_124.wav", "browse: key + bpm");
    expect(list("{\"loud\": \"-10..-8\"}") == "kick_punch.wav kick_round.wav sub_808_C2.wav", "browse: loud");
    expect(list("{\"root\": \"c2..c3\"}") == "sub_808_C2.wav", "browse: root");
    expect(list("{\"query\": \"keys\", \"length\": \">4\"}") == "keys_Am_124.wav keys_C_90.wav keys_Eb_120.wav", "browse: words + length");
    expect(list("{\"bpm\": \"120 130\"}").rfind("ERROR", 0) == 0, "browse: a filter value with a space is refused");
    expect(list("{\"like\": \"a\\\"b.wav\"}").rfind("ERROR", 0) == 0, "browse: a like path with a quote is refused");
    const std::vector<std::string> like = names(filesOf(f.call("browse", "{\"like\": " + quoted(root + "/Pack A/Kicks/kick_punch.wav") + "}")));
    expect(like.size() >= 2 && like[0] == "kick_round.wav" && like[1] == "kick_far.wav", ("browse: like ranks nearest first: " + joined(like)).c_str());

    Json eb = f.call("browse", "{\"query\": \"keys_Eb\"}");
    const Json e0 = filesOf(eb).array.empty() ? Json() : filesOf(eb).array[0];
    expect(e0.text("key_from") == "audio" && e0.text("bpm_from") == "audio", "browse: a key and tempo only heard say key_from/bpm_from audio");
    Json am = f.call("browse", "{\"query\": \"keys_Am\"}");
    const Json a0 = filesOf(am).array.empty() ? Json() : filesOf(am).array[0];
    expect(a0.text("key_from") == "name" && a0.text("bpm_from") == "name", "browse: a named key and tempo say name");
    Json vox = f.call("browse", "{\"type\": \"vocal\"}");
    const Json v0 = filesOf(vox).array.empty() ? Json() : filesOf(vox).array[0];
    expect(v0.text("root") == "Bb3", "browse: a pitched one-shot's root as a note name");
  }

  // 2b. fits_song: the fit, its move and why, best first.
  {
    fit::SongContext c;
    c.keyMask = cMaj;
    c.bpm = 120;
    lib.ix.setSongContext(c);
    Json r = f.call("browse", "{\"shot\": \"loop\", \"fits_song\": true}");
    const Json fl = filesOf(r);
    const Json* files = &fl;
    std::vector<std::string> n = names(fl);
    expect(!Fixture::isError(r) && n.size() == 3 && n[0] == "drums_120.wav" && has(n, "keys_Am_124.wav") && has(n, "keys_Eb_120.wav") &&
               !has(n, "keys_C_90.wav"),
           ("fits_song: kept loops, best first: " + joined(n)).c_str());
    bool fields = !files->array.empty();
    double last = 2;
    for (const Json& j : files->array) {
      const Json* fv = j.find("fit");
      fields = fields && fv && fv->number >= fit::kKeep - 1e-6 && fv->number <= last + 1e-9 && j.find("transpose") && !j.text("why").empty();
      if (fv) last = fv->number;
    }
    expect(fields, "fits_song: every file has fit (>= 0.7, falling), transpose and why");
    for (const Json& j : files->array)
      if (j.text("path").find("keys_Eb_120") != std::string::npos)
        expect(j.find("transpose") && j.find("transpose")->number == -3 && j.text("why").find("Fits after") != std::string::npos, "fits_song: Eb major moves -3 st");
    Json strict = f.call("browse", "{\"shot\": \"loop\", \"fits_min\": 0.95}");
    expect(names(filesOf(strict)).size() == 2, "fits_min: a higher bar keeps fewer (the two perfect fits)");
    expect(Fixture::isError(f.call("browse", "{\"fits_min\": 1.5}")), "fits_min: out of range is refused");
  }

  // 2c. similar_samples.
  {
    const std::string kick = root + "/Pack A/Kicks/kick_punch.wav";
    Json r = f.call("similar_samples", "{\"path\": " + quoted(kick) + ", \"count\": 2}");
    std::vector<std::string> n = names(filesOf(r));
    expect(!Fixture::isError(r) && n.size() == 2 && n[0] == "kick_round.wav" && n[1] == "kick_far.wav",
           ("similar_samples: nearest first, itself left out: " + joined(n)).c_str());
    n = names(filesOf(f.call("similar_samples", "{\"path\": " + quoted(kick) + ", \"same_pack\": true}")));
    expect(has(n, "kick_round.wav") && !has(n, "kick_far.wav"), "similar_samples: same_pack stays in Pack A");
    n = names(filesOf(f.call("similar_samples", "{\"path\": " + quoted(kick) + ", \"count\": 4}")));
    const std::vector<std::string> any = names(filesOf(f.call("similar_samples", "{\"path\": " + quoted(kick) + ", \"count\": 4, \"any_type\": true}")));
    expect(n.size() == 4 && any.size() == 4 && n[2] == "sub_808_C2.wav" && any[0] == "kick_round.wav", "similar_samples: other types rank after (any_type mixes them)");
    expect(Fixture::isError(f.call("similar_samples", "{\"path\": \"/etc/hosts\"}")), "similar_samples: a file outside the library is refused");
    expect(Fixture::isError(f.call("similar_samples", "{\"path\": " + quoted(kick) + ", \"count\": 101}")), "similar_samples: count stays within 1..100");
    expect(Fixture::isError(f.call("similar_samples", "{}")), "similar_samples: needs a path");
  }

  // 2d. library_status.
  {
    Json r = f.call("library_status", "{}");
    const Json d = Fixture::data(r);
    expect(!Fixture::isError(r) && d.find("files") && d.find("files")->number == 10 && d.find("audio") && d.find("audio")->number == 10 &&
               d.find("analysed") && d.find("analysed")->number == 10 && d.find("waiting")->number == 0 && d.find("cap_reached") && !d.find("cap_reached")->boolean &&
               d.find("roots") && d.find("roots")->array.size() == 1,
           "library_status: counts, roots and the cap");
    browse::FileMeta old;
    old.path = root + "/Pack A/old.wav";
    old.kind = browse::Kind::Audio;
    old.analysed = true;  // a version 4 entry: no facts yet
    lib.ix.put(old);
    const Json d2 = Fixture::data(f.call("library_status", "{}"));
    expect(d2.find("waiting") && d2.find("analysed") && d2.find("waiting")->number == 1 && d2.find("analysed")->number == 10, "library_status: an entry without facts waits");
    lib.ix.holdFor(30);
    expect(!Fixture::data(f.call("library_status", "{}")).text("paused").empty(), "library_status: a hold says why it waits");
  }

  fs::remove_all(lib.dir);
  return finish();
}
