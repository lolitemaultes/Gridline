// Gridline - K-321o: Track Receipt for assistants. track_receipt measures the open project and returns
// the receipt as a version, track_receipt_compare says what changed between two versions (kept ids or
// version objects), track_receipt_export writes the spreadsheet / PDF / CSV / JSON (with the detail and
// the Changes since a kept version) into the export or project folder. None of them changes the project.
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include "../../src/core/Document.h"
#include "../../src/core/Mcp.h"
#include "../../src/core/ProjectScript.h"
#include "../../src/core/ReceiptSnapshot.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::mcp;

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

  explicit Fixture(Song s) {
    doc.reset(std::move(s));
    rpc("initialize", jobj({{"protocolVersion", jstr("2025-06-18")}, {"clientInfo", jobj({{"name", jstr("k321o")}})}}));
  }
  Json rpc(const std::string& method, Json params = Json::makeObject()) {
    Json m = jobj({{"jsonrpc", jstr("2.0")}, {"id", jnum(nextId++)}, {"method", jstr(method)}, {"params", params}});
    return parseJ(session.handle(dump(m)));
  }
  Json call(const std::string& tool, Json args = Json::makeObject()) {
    Json r = rpc("tools/call", jobj({{"name", jstr(tool)}, {"arguments", args}}));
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

std::string readAll(const std::string& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

const Json* songIn(const Json& version, const std::string& key) {
  if (const Json* songs = version.find("songs"))
    for (const Json& s : songs->array)
      if (s.text("key") == key) return &s;
  return nullptr;
}

// 2 s of the master (file seconds 1..3) at the song start.
Song project(const std::string& dir, double b = 3.0) {
  Song s = prj::base();
  const ObjectId c = prj::audioChannel(s, prj::writeFile(dir, prj::nameA("Master"), 6.0));
  prj::addClip(s, c, 1.0, b, 0.0);
  return s;
}

void testListed(Fixture& f) {
  const Json list = f.rpc("tools/list");
  int found = 0;
  bool readOnlyOk = true;
  if (const Json* tools = list.find("result") ? list.find("result")->find("tools") : nullptr)
    for (const Json& t : tools->array) {
      const std::string n = t.text("name");
      if (n != "track_receipt" && n != "track_receipt_compare" && n != "track_receipt_export") continue;
      ++found;
      const Json* an = t.find("annotations");
      const bool ro = an && an->find("readOnlyHint") && an->find("readOnlyHint")->boolean;
      if (ro != (n != "track_receipt_export")) readOnlyOk = false;
    }
  expect(found == 3, "tools/list: track_receipt, track_receipt_compare and track_receipt_export are listed");
  expect(readOnlyOk, "tools/list: measuring and comparing are read-only; the export writes a file");
}

void testMeasure(const std::string& dir) {
  Song s = project(dir);
  // An earlier version kept in the project (1 s used), to compare with.
  receipt::Saved sv;
  {
    Song old = project(dir, 2.0);
    receipt::Snapshot early = receipt::snapshotOf(prj::run(old), "2026-12-01T10:00:00");
    receipt::keepSnapshot(sv, early);
  }
  s.trackReceipt = receipt::savedToJson(sv);
  const std::string keptId = receipt::keptSnapshots(sv).at(0).id;

  Fixture f(s);
  testListed(f);
  const Song before = f.doc.song();
  const size_t historyBefore = f.doc.history().position();

  const Json res = f.call("track_receipt");
  expect(!Fixture::isError(res), ("track_receipt: measures the open project (" + Fixture::text(res) + ")").c_str());
  const Json d = Fixture::data(res);
  const Json* version = d.find("version");
  const Json* song = version ? songIn(*version, prj::kSongA) : nullptr;
  expect(song && song->num("usedMs") == 2000, "track_receipt: 2 s of the original used (usedMs 2000)");
  expect(song && song->num("tier") == 2, "track_receipt: tier 2");
  receipt::Snapshot back;
  expect(version && receipt::fromJson(dump(*version), back) && back.songs.size() == 1, "track_receipt: the version reads back as a snapshot");
  const Json* kept = d.find("kept");
  expect(kept && kept->array.size() == 1 && kept->array[0].text("id") == keptId, "track_receipt: lists the kept versions by id");
  expect(f.doc.song() == before && f.doc.history().position() == historyBefore, "track_receipt: the project is unchanged");

  // Compare: kept id against the version just measured: 1 s -> 2 s, file seconds 2..3 newly used.
  const Json cmp = f.call("track_receipt_compare", jobj({{"before", jstr(keptId)}, {"after", version ? *version : Json()}}));
  expect(!Fixture::isError(cmp), ("track_receipt_compare: kept id against a version object (" + Fixture::text(cmp) + ")").c_str());
  const Json cd = Fixture::data(cmp);
  const Json* songs = cd.find("songs");
  const Json* sd = songs && songs->array.size() == 1 ? &songs->array[0] : nullptr;
  expect(sd && sd->text("change") == "changed" && sd->num("secondsBefore") == 1.0 && sd->num("secondsAfter") == 2.0,
         "track_receipt_compare: the song went from 1 s to 2 s");
  const Json* parts = sd ? sd->find("parts") : nullptr;
  const Json* added = parts && !parts->array.empty() ? parts->array[0].find("newlyUsed") : nullptr;
  expect(added && added->array.size() == 1 && added->array[0].array.size() == 2 && std::fabs(added->array[0].array[0].number - 2.0) < 0.05 &&
             std::fabs(added->array[0].array[1].number - 3.0) < 0.05,
         "track_receipt_compare: seconds 2-3 of the original newly used");
  const Json same = f.call("track_receipt_compare", jobj({{"before", jstr(keptId)}, {"after", jstr(keptId)}}));
  expect(!Fixture::isError(same) && Fixture::data(same).find("empty") && Fixture::data(same).find("empty")->boolean,
         "track_receipt_compare: a version against itself has no changes");
  expect(Fixture::isError(f.call("track_receipt_compare", jobj({{"before", jstr("0000000000000000")}, {"after", jstr(keptId)}}))),
         "track_receipt_compare: an unknown id is refused");
  expect(Fixture::isError(f.call("track_receipt_compare", jobj({{"before", jobj({{"songs", jstr("x")}})}, {"after", jstr(keptId)}}))),
         "track_receipt_compare: an object that is not a version is refused");
  expect(f.doc.song() == before, "track_receipt_compare: the project is unchanged");

  // Export.
  const std::string out = (prj::fs::path(dir) / "exports").string();
  f.env.exportDir = out;
  f.env.projectPath = (prj::fs::path(dir) / "song.gridline").string();
  f.env.allowEdits = true;
  const Json csv = f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr("r/song.csv")}, {"detail", jbool(true)}}));
  expect(!Fixture::isError(csv), ("track_receipt_export: csv with the detail (" + Fixture::text(csv) + ")").c_str());
  const std::string csvPath = Fixture::data(csv).text("path");
  const std::string csvText = readAll(csvPath);
  // (Gridline answers with the folder's real place: the test's own spelling can be a short Windows name or go over a link)
  const std::string real = prj::fs::weakly_canonical(prj::fs::path(out)).string();
  expect(csvPath.find(real) == 0 && csvText.find("Plays in song (s)") != std::string::npos,
         "track_receipt_export: written into the export folder, with how each sample is used");
  const Json plain = f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr("r/plain.csv")}}));
  expect(!Fixture::isError(plain) && readAll(Fixture::data(plain).text("path")).find("Plays in song (s)") == std::string::npos,
         "track_receipt_export: without detail, the licence figures only");
  const Json xml = f.call("track_receipt_export", jobj({{"format", jstr("xml")}, {"path", jstr("r/song.xml")}, {"detail", jbool(true)},
                                                        {"compare_with", jstr(keptId)}}));
  const std::string xmlText = Fixture::isError(xml) ? std::string() : readAll(Fixture::data(xml).text("path"));
  expect(xmlText.find("<Worksheet ss:Name=\"Changes\"") != std::string::npos && xmlText.find("Changes since 2026-12-01") != std::string::npos,
         "track_receipt_export: compare_with adds the Changes sheet");
  const Json js = f.call("track_receipt_export", jobj({{"format", jstr("json")}, {"path", jstr("r/song.json")}}));
  receipt::Snapshot fromFile;
  expect(!Fixture::isError(js) && receipt::fromJson(readAll(Fixture::data(js).text("path")), fromFile) && fromFile.songs.size() == 1 &&
             fromFile.songs[0].usedMs == 2000,
         "track_receipt_export: the json is a version");
  const Json pdf = f.call("track_receipt_export", jobj({{"format", jstr("pdf")}, {"path", jstr("r/song.pdf")}}));
  expect(!Fixture::isError(pdf) && readAll(Fixture::data(pdf).text("path")).rfind("%PDF-", 0) == 0, "track_receipt_export: pdf");
  const Json badExt = f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr("r/song.txt")}}));
  expect(Fixture::isError(badExt) && Fixture::text(badExt).find("the file name must end in .csv") != std::string::npos,
         "track_receipt_export: a path without the format's extension is refused (the export tools' wording)");
  const std::string outside = (prj::fs::path(dir).parent_path() / "outside.csv").string();
  const Json badPath = f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr("../../outside.csv")}}));
  const Json badAbs = f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr(outside)}}));
  expect(Fixture::isError(badPath) && Fixture::text(badPath).find("outside the folders assistants may write to") != std::string::npos &&
             Fixture::isError(badAbs) && Fixture::text(badAbs).find("outside the folders assistants may write to") != std::string::npos &&
             !prj::fs::exists(outside),
         "track_receipt_export: a path outside the allowed folders is refused (relative or absolute; the export tools' wording)");
  {  // Edits switched off (the app's default): the export writes a file, so it is refused; measuring and comparing still work.
    f.env.allowEdits = false;
    const Json off = f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr("r/off.csv")}}));
    expect(Fixture::isError(off) && Fixture::text(off).find("switched off") != std::string::npos && !prj::fs::exists(prj::fs::path(out) / "r" / "off.csv"),
           "track_receipt_export: a writing tool, refused while edits are switched off (no file written)");
    expect(!Fixture::isError(f.call("track_receipt")) &&
               !Fixture::isError(f.call("track_receipt_compare", jobj({{"before", jstr(keptId)}, {"after", jstr(keptId)}}))),
           "track_receipt, track_receipt_compare: read-only, allowed while edits are switched off");
    f.env.allowEdits = true;
  }
  expect(Fixture::isError(f.call("track_receipt_export",
                                 jobj({{"format", jstr("csv")}, {"path", jstr("r/c.csv")}, {"compare_with", jstr(keptId)}}))),
         "track_receipt_export: compare_with without detail is refused");
  expect(Fixture::isError(f.call("track_receipt_export", jobj({{"format", jstr("csv")}, {"path", jstr("r/c.csv")}, {"detail", jbool(true)},
                                                               {"compare_with", jstr("ffffffffffffffff")}}))),
         "track_receipt_export: an unknown kept id is refused");
  expect(f.doc.song() == before && f.doc.history().position() == historyBefore, "track_receipt_export: the project is unchanged");
}

// K-602: the song edited while a receipt with Heard is being made (at once, and while it listens): the figures are all
// those of the song as it was when it started.
void testEditedMeanwhile(const std::string& dir) {
  Fixture f(project(dir));
  f.env.jobs.background = true;
  for (const bool listening : {false, true}) {
    const Song asked = f.doc.song();
    const double job = Fixture::data(f.call("track_receipt", jobj({{"heard", jbool(true)}, {"wait", jbool(false)}}))).num("job");
    Json state;
    bool during = false, edited = false;
    for (int i = 0; i < 6000; ++i) {
      state = Fixture::data(f.call("get_job", jobj({{"job", jnum(job)}})));
      const bool done = state.text("state") == "done" || state.text("state") == "failed";
      if (!edited && (!listening || done || state.text("status").find("Listening") != std::string::npos)) {
        edited = true, during = !done;
        f.doc.editSong("Move and shorten", [](Song& s) { s.playlist.front().start += 9600, s.playlist.front().audioEnd = 1.5; });
      }
      if (done) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      f.env.limiter = {};
    }
    const Json* result = state.find("result");
    const Json data = result ? (result->find("structuredContent") ? *result->find("structuredContent") : *result) : Json();
    const Json* version = data.find("version");
    const Json* song = version ? songIn(*version, prj::kSongA) : nullptr;
    std::printf("# edited %s: used %.0f ms, heard %.0f ms\n", listening ? "while listening" : "at once", song ? song->num("usedMs") : -1.0,
                song ? song->num("heardMs") : -1.0);
    expect(during && song && song->num("usedMs") == 2000 && song->num("heardMs") == 2000,
           listening ? "track_receipt: an edit while it listens changes no figure of it" : "track_receipt: an edit right after it was asked changes no figure of it");
    f.doc.editSong("Back", [&](Song& s) { s = asked; });
  }
}

}  // namespace

int main() {
  const prj::fs::path dir = prj::fs::temp_directory_path() / "gridline_k321o_mcp";
  prj::fs::remove_all(dir);
  prj::fs::create_directories(dir / "config");
#if defined(_WIN32)  // (the hash cache)
  _putenv_s("GRIDLINE_CONFIG_HOME", (dir / "config").string().c_str());
#else
  setenv("GRIDLINE_CONFIG_HOME", (dir / "config").c_str(), 1);
#endif
  testMeasure(dir.string());
  testEditedMeanwhile(dir.string());
  prj::fs::remove_all(dir);
  return finish();
}
