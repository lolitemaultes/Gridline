// Gridline - K-534: the Studio / Tracker snapshot, core part (no UI). Clips and Smooth leave 0.8.0 and
// Studio and the Tracker must stay exactly as they are (user, 2026-12-11), proven by comparing a
// snapshot taken before the removal with one taken after every step (tools/k534_snapshot.py).
// This program writes the snapshot's text parts into a folder:
//   keys_studio.tsv, keys_studio_cmd.tsv, keys_tracker.tsv   every command's chords in each key set
//   keys_live.tsv, keys_logic.tsv, keys_logic_cmd.tsv        Clips' and Smooth's sets (Studio / Tracker with them)
//   settings.tsv          every registered setting and its default, minus the Clips / Smooth-only keys
//   mcp_tools.tsv         every assistant tool: name, input schema (the layout tool's description,
//                         which names the layouts, is left out)
//   mcp_layout.json       the layout tool's Studio and Tracker entries
//   projects.tsv          each fixture project: the bytes saved after open (hash, size) and a render digest
//   k534_snapshot_core <folder>      (without a folder: a temporary one, and the parts are checked)
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/Keymap.h"
#include "core/Mcp.h"
#include "core/Project.h"
#include "core/ProjectScript.h"
#include "core/Settings.h"
#include "core/TrackerKeys.h"
#include "engine/Render.h"
#include "fixtures/TestSong.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

Json parseJ(const std::string& t) {
  Json j;
  mcp::parse(t, j);
  return j;
}
std::string dumpJ(const Json& j) { return mcp::dump(j); }

// Settings only Clips or Smooth read (K-534 plan section 1); they leave the snapshot so their removal
// is not a Studio / Tracker difference. Keys K-534 itself adds are listed too (ui.notice.k534, ui.layoutBefore).
bool clipsSmoothKey(const std::string& k) {
  static const char* const exact[] = {"ui.braid.smooth", "ui.braid.clips", "ui.devchain.natural.smooth", "ui.devchain.natural.clips",
                                      "piano.smoothLane", "piano.smoothNoteColour", "transport.smoothRememberSeek", "record.midi.takeFolders",
                                      "ui.notice.k534", "ui.layoutBefore"};
  static const char* const prefix[] = {"ui.logic", "ui.cbar.", "smooth.", "live.pluginWindows", "layout.live.", "layout.logic.",
                                       "ui.layoutVersion.live", "ui.layoutVersion.logic", "keys.bindings.live", "keys.bindings.logic",
                                       "ui.layout.logic"};
  for (const char* e : exact)
    if (k == e) return true;
  for (const char* p : prefix)
    if (k.rfind(p, 0) == 0) return true;
  // clips.*: Clips' own, except the follow action switch the other layouts read.
  if (k.rfind("clips.", 0) == 0) return k != "clips.followActions";
  return false;
}

std::string chords(const keys::Keymap& k, const keys::Command& c) {
  std::string s;
  for (const keys::Chord& ch : k.bindings(c.id)) s += keys::format(ch) + ";";
  return s;
}

void writeKeys(const fs::path& dir) {
  struct Set {
    const char* file;
    keys::Profile p;
    bool sep;
  };
  for (const Set& st : {Set{"keys_studio.tsv", keys::Profile::Studio, false}, Set{"keys_studio_cmd.tsv", keys::Profile::Studio, true},
                        Set{"keys_tracker.tsv", keys::Profile::Tracker, false}}) {
    // (K-534 enum step: keys_live / keys_logic / keys_logic_cmd went with those sets; a saved keys.profile
    // live / logic runs Studio's or the Tracker's set, which the dumps above cover.)
    keys::Keymap k;
    k.setProfile(st.p, st.sep);
    std::ofstream f(dir / st.file, std::ios::binary);
    for (const keys::Command& c : keys::commands())
      f << c.id << '\t' << static_cast<int>(c.context) << '\t' << chords(k, c) << '\n';
    if (st.p == keys::Profile::Tracker)
      for (const trackerkeys::Row& r : trackerkeys::rows()) {
        f << "tracker." << trackerkeys::areaId(r.area) << '\t' << r.id << '\t';
        for (const std::string& x : r.chords) f << x << ';';
        f << '\n';
      }
  }
}

size_t writeSettings(const fs::path& dir) {
  Settings s;
  std::ofstream f(dir / "settings.tsv", std::ios::binary);
  size_t n = 0;
  for (const std::string& k : s.keys()) {
    if (clipsSmoothKey(k)) continue;
    const Json* d = s.defaultValue(k);
    f << k << '\t' << (d ? dumpJ(*d) : std::string("-")) << '\n';
    ++n;
  }
  return n;
}

struct Mcp {
  Document doc;
  script::SimpleProjectHost host{doc};
  mcp::Environment env{doc, host};
  mcp::Session session{env};
  int next = 1;
  Mcp() {
    doc.reset(makeTestSong());
    env.now = [] { return 1000.0; };
    rpc("initialize", parseJ("{\"protocolVersion\": \"2025-06-18\", \"clientInfo\": {\"name\": \"k534\"}}"));
  }
  Json rpc(const std::string& method, Json params) {
    Json m = Json::makeObject();
    m.object["jsonrpc"] = Json::makeString("2.0");
    m.object["id"] = Json::makeNumber(next++);
    m.object["method"] = Json::makeString(method);
    m.object["params"] = std::move(params);
    return parseJ(session.handle(dumpJ(m)));
  }
};

size_t writeMcp(const fs::path& dir) {
  Mcp m;
  const Json list = m.rpc("tools/list", Json::makeObject());
  std::ofstream f(dir / "mcp_tools.tsv", std::ios::binary);
  size_t n = 0;
  if (const Json* r = list.find("result"))
    if (const Json* tools = r->find("tools"))
      for (const Json& t : tools->array) {
        const std::string name = t.text("name");
        const Json* schema = t.find("inputSchema");
        // (the layout tool's description names every layout: it is expected to change with K-534)
        f << name << '\t' << (name == "layout" ? std::string("-") : t.text("description")) << '\t' << (schema ? dumpJ(*schema) : std::string("-")) << '\n';
        ++n;
      }
  Json args = Json::makeObject();
  Json call = Json::makeObject();
  call.object["name"] = Json::makeString("layout");
  call.object["arguments"] = args;
  const Json res = m.rpc("tools/call", call);
  std::ofstream g(dir / "mcp_layout.json", std::ios::binary);
  if (const Json* r = res.find("result"))
    if (const Json* sc = r->find("structuredContent"))
      if (const Json* ls = sc->find("layouts"))
        for (const Json& l : ls->array)
          if (l.text("id") == "studio" || l.text("id") == "tracker") g << dumpJ(l) << '\n';
  return n;
}

uint64_t fnv(const void* p, size_t n, uint64_t h = 1469598103934665603ull) {
  const auto* b = static_cast<const unsigned char*>(p);
  for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  return h;
}

size_t writeProjects(const fs::path& dir) {
  const fs::path fix = fs::path(GL_SOURCE_DIR) / "tests" / "fixtures";
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(fix))
    if (e.path().extension() == ".json" && e.path().filename().string().find("gridline") != std::string::npos) files.push_back(e.path());
  std::sort(files.begin(), files.end());
  std::ofstream f(dir / "projects.tsv", std::ios::binary);
  size_t n = 0;
  auto one = [&](const std::string& name, const Song& song) {
    const std::string text = projectToText(song);
    RenderOptions o;
    o.sampleRate = 44100;
    AudioBuffer buf = renderSong(song, o);
    if (buf.frames == 0 && !song.patterns.empty()) {  // nothing on the playlist: its first pattern, one loop
      o.patternMode = true;
      o.pattern = song.patterns.front().id;
      buf = renderSong(song, o);
    }
    char line[256];
    std::snprintf(line, sizeof line, "%s\tsaved %016llx %zu\trender %016llx %zu\n", name.c_str(), static_cast<unsigned long long>(fnv(text.data(), text.size())),
                  text.size(), static_cast<unsigned long long>(fnv(buf.data.data(), buf.data.size() * sizeof(float))), buf.frames);
    f << line;
    ++n;
  };
  one("makeTestSong", makeTestSong());
  for (const fs::path& p : files) {
    Song s;
    std::string err;
    if (!loadProject(p.string(), s, &err)) {
      f << p.filename().string() << "\tnot loaded: " << err << '\n';
      continue;
    }
    one(p.filename().string(), s);
  }
  return n;
}

}  // namespace

int main(int argc, char** argv) {
  const bool given = argc > 1;
  const fs::path dir = given ? fs::path(argv[1]) : fs::temp_directory_path() / "gridline_k534_snapshot_core";
  std::error_code ec;
  fs::create_directories(dir, ec);
  writeKeys(dir);
  const size_t settings = writeSettings(dir);
  const size_t tools = writeMcp(dir);
  const size_t projects = writeProjects(dir);
  std::printf("k534 snapshot core: %zu settings, %zu tools, %zu projects -> %s\n", settings, tools, projects, dir.string().c_str());
  if (given) return 0;
  // As a test: every part is written and not empty, and Clips / Smooth keys are left out.
  for (const char* f : {"keys_studio.tsv", "keys_studio_cmd.tsv", "keys_tracker.tsv", "settings.tsv", "mcp_tools.tsv", "mcp_layout.json", "projects.tsv"})
    expect(fs::exists(dir / f) && fs::file_size(dir / f) > 0, (std::string("part written: ") + f).c_str());
  expect(settings > 100 && tools > 20 && projects >= 3, "the parts have their rows");
  expect(clipsSmoothKey("ui.logicToolbar") && clipsSmoothKey("clips.tileSize") && !clipsSmoothKey("clips.followActions") &&
             !clipsSmoothKey("ui.mixerLayout"),
         "Clips / Smooth keys are told from the others");
  std::ifstream lay(dir / "mcp_layout.json");
  std::string all((std::istreambuf_iterator<char>(lay)), std::istreambuf_iterator<char>());
  expect(all.find("\"studio\"") != std::string::npos && all.find("\"tracker\"") != std::string::npos && all.find("\"live\"") == std::string::npos,
         "the layout tool's Studio and Tracker entries, no others");
  return finish();
}
