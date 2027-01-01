// Gridline — K-478 L5: the library tools' shared half (Mcp.h): search results with the library's facts and
// the fit to the song, "more like this", and the indexer's state. The app's bridge (app/McpUi.cpp) and the
// tests call these; McpSong.cpp turns them into the browse, similar_samples and library_status tools.
#include <cmath>
#include "BrowserIndex.h"
#include "LibraryFit.h"
#include "Mcp.h"

namespace gl::mcp {

namespace {
AppBridge::LibraryFile fileOf(const browse::FileMeta& m) {
  AppBridge::LibraryFile f;
  f.path = m.path, f.kind = browse::kindName(m.kind), f.seconds = m.seconds, f.bpm = m.bpm, f.key = m.key, f.minor = m.minor;
  f.tags = m.tags;
  for (const auto& t : m.fileTags) f.tags.push_back(t);
  f.sound = m.type.empty() ? m.sound : m.type;
  f.soundConf = m.type.empty() ? 0.0f : m.typeConf;
  f.shot = sound::shotName(m.shot);
  f.root = m.root;
  f.tone = m.tone;
  f.lufs = m.lufs, f.peak = m.peakDb;
  f.keyHeard = m.keyHeard && m.key >= 0;
  f.bpmHeard = m.bpmHeard && m.bpm > 0;
  return f;
}
}  // namespace

std::vector<AppBridge::LibraryFile> librarySearch(const browse::Index& ix, const std::string& query, size_t limit) {
  const browse::Query q = browse::parseQuery(query);
  const fit::SongContext ctx = ix.songContext();
  std::vector<AppBridge::LibraryFile> v;
  for (const browse::FileMeta& m : ix.search(q, limit)) {
    AppBridge::LibraryFile f = fileOf(m);
    if (q.fitsMin >= 0) {
      const fit::Result r = fit::fit(browse::fitSound(m), ctx);
      f.hasFit = true, f.fit = r.score, f.transpose = r.transpose, f.why = r.why;
    }
    v.push_back(std::move(f));
  }
  return v;
}

std::vector<AppBridge::LibraryFile> librarySimilar(const browse::Index& ix, const std::string& path, size_t count, bool samePack, bool anyType) {
  browse::Query q;
  q.like = path;
  q.likeSamePack = samePack;
  q.likeAnyType = anyType;
  std::vector<AppBridge::LibraryFile> v;
  for (const browse::FileMeta& m : ix.search(q, count)) v.push_back(fileOf(m));
  return v;
}

Json libraryStatus(const browse::Index& ix, const std::vector<std::string>& roots) {
  const browse::Index::Status st = ix.status();
  Json r = Json::makeArray();
  for (const auto& p : roots) r.array.push_back(jstr(p));
  Json j = jobj({{"files", jnum(static_cast<double>(st.files))},
                 {"audio", jnum(static_cast<double>(st.audio))},
                 {"analysed", jnum(static_cast<double>(st.analysed))},
                 {"waiting", jnum(static_cast<double>(st.waiting))},
                 {"busy", jbool(st.busy)},
                 {"roots", std::move(r)},
                 {"cap_reached", jbool(st.capReached)},
                 {"max_files", jnum(static_cast<double>(browse::Index::kMaxFiles))}});
  if (st.quiet) j.object["not_analysed"] = jnum(static_cast<double>(st.quiet));  // in folders the user keeps out of it
  if (st.waiting && st.off) j.object["paused"] = jstr("analysing the sample folders is off (Settings > Files > Sample library)");
  else if (st.waiting && st.onBattery) j.object["paused"] = jstr("waiting while the computer runs on its battery");
  else if (st.held) j.object["paused"] = jstr("waiting while the song plays, something is dragged or the sound engine is busy");
  return j;
}

}  // namespace gl::mcp
