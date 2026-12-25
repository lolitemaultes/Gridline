// Gridline - K-483: render_in_place for assistants, the menus' "Render clip to audio" (clips) and "Render to an audio clip"
// (playlist tracks, mixer tracks) with the same renders and the same placing (engine/ClipRender.h, engine/SourceRender.h).
// A job: it renders a copy of the song on a worker, then changes the song in one undo step on the app's own thread. What the user
// changed meanwhile stays: a clip moved or edited since is left alone, another project opened since ends it.
#include <algorithm>
#include <filesystem>
#include <set>
#include "../engine/ClipRender.h"
#include "../engine/SourceRender.h"
#include "Document.h"
#include "McpInternal.h"

namespace gl::mcp::detail {

namespace {

namespace sr = srcrender;

std::string folderOf(const Environment& env) {
  if (!env.renderedDir.empty()) return env.renderedDir;
  if (env.projectPath.empty()) return {};
  return (std::filesystem::path(env.projectPath).parent_path() / "Rendered").string();
}

ToolResult applyClips(Environment& env, const std::vector<ClipRendered>& renders) {
  std::vector<ClipRendered> same;
  for (const ClipRendered& r : renders)
    if (const Clip* c = env.doc.song().clip(r.was.id); c && *c == r.was) same.push_back(r);
  if (same.empty()) return fail("the clips were changed while they were rendered: nothing was replaced");
  std::vector<ObjectId> made;
  env.doc.editSong("render clips to audio", [&](Song& x) { made = placeClipRenders(x, same); });
  Json ids = Json::makeArray(), files = Json::makeArray();
  for (ObjectId id : made) ids.array.push_back(jnum(id));
  for (const ClipRendered& r : same) files.array.push_back(jstr(r.path));
  Json j = jobj({{"clips", ids}, {"files", files}});
  if (same.size() < renders.size()) j.object["leftAlone"] = jnum(static_cast<double>(renders.size() - same.size()));  // changed meanwhile
  return ok(j, "rendered " + std::to_string(made.size()) + (made.size() == 1 ? " clip" : " clips") + " in place");
}

ToolResult applyTracks(Environment& env, const std::vector<sr::Rendered>& renders, bool mute) {
  std::vector<sr::Placed> placed;
  sr::PlaceOptions po;
  po.muteSource = mute;
  env.doc.editSong("render tracks to audio", [&](Song& x) { placed = sr::placeEach(x, renders, po); });
  Json ids = Json::makeArray(), files = Json::makeArray();
  for (const sr::Placed& p : placed)
    if (p.clip != kNoId) ids.array.push_back(jnum(p.clip));
  for (const sr::Rendered& r : renders) files.array.push_back(jstr(r.path));
  const size_t n = ids.array.size();
  return ok(jobj({{"clips", ids}, {"files", files}, {"mutedSources", jbool(mute)}}), "rendered " + std::to_string(n) + (n == 1 ? " track" : " tracks") + " to audio clips");
}

JobWork pRenderInPlace(Environment& env, const Json& a, std::string& err) {
  if (env.propose) {
    err = kNoFilesProposed;
    return nullptr;
  }
  if ((has(a, "clips") ? 1 : 0) + (has(a, "tracks") ? 1 : 0) + (has(a, "mixer") ? 1 : 0) != 1) {
    err = "give one of clips, tracks or mixer";
    return nullptr;
  }
  const std::string dir = folderOf(env);
  if (dir.empty()) {
    err = "the project has no folder yet: ask the user to save it first";
    return nullptr;
  }
  const auto song = std::make_shared<Song>(env.snapshot());
  const int rate = env.renderRate > 0 ? env.renderRate : 44100;
  const uint64_t project = env.doc.projectEpoch();
  // On the app's thread once the work is done, inside the undo step finalizeJob opens.
  const auto sameProject = [project](Environment& e) { return e.doc.projectEpoch() == project; };
  const char* const kOther = "another project was opened while it rendered: nothing was changed";

  if (const Json* list = a.find("clips")) {
    std::set<ObjectId> ids;
    for (const Json& n : list->array) {
      const auto id = static_cast<ObjectId>(std::llround(n.number));
      const Clip* c = song->clip(id);
      if (!c) {
        err = "no clip with id " + std::to_string(id) + " (get_playlist lists them)";
        return nullptr;
      }
      if (c->kind == ClipKind::Automation) {
        err = "clip " + std::to_string(id) + " is an automation clip: it makes no sound";
        return nullptr;
      }
      if (c->track >= 0 && c->track < static_cast<int>(song->tracks.size()) && song->tracks[static_cast<size_t>(c->track)].locked) {
        err = "clip " + std::to_string(id) + " is on a locked track";
        return nullptr;
      }
      ids.insert(id);
    }
    if (ids.empty()) {
      err = "no clips given";
      return nullptr;
    }
    return [song, ids, dir, rate, sameProject, kOther](Job& job) {
      job.setStatus("Rendering");
      std::string e;
      auto renders = std::make_shared<std::vector<ClipRendered>>(
          renderClipsForPlace(*song, ids, dir, rate, &e, [&job](double p) { job.progress.store(std::clamp(p, 0.0, 1.0)); }, &job.cancel));
      if (renders->size() != ids.size()) return fail(e.empty() ? "the clips make no sound, or the files could not be written" : e);
      ToolResult r;
      r.changed = true;
      r.apply = [renders, sameProject, kOther](Environment& env2) { return sameProject(env2) ? applyClips(env2, *renders) : fail(kOther); };
      return r;
    };
  }

  std::vector<sr::Source> each;
  if (const Json* list = a.find("tracks")) {
    std::vector<int> tracks;
    for (const Json& n : list->array) tracks.push_back(static_cast<int>(std::llround(n.number)) - 1);
    each = sr::eachPlaylistTrack(*song, tracks);
  } else {
    std::vector<ObjectId> tracks;
    for (const Json& n : a.find("mixer")->array) {
      const MixerTrack* m = mixerAt(*song, std::llround(n.number), err);
      if (!m) return nullptr;
      if (m->id == song->masterId()) {
        err = "the master is the whole song: use render_audio";
        return nullptr;
      }
      tracks.push_back(m->id);
    }
    each = sr::eachMixerTrack(*song, tracks);
  }
  if (each.empty()) {
    err = "nothing to render: no notes or audio on those tracks";
    return nullptr;
  }
  for (const sr::Source& s : each)
    if (!sr::renderable(*song, s, &err)) return nullptr;
  const bool mute = argBool(a, "mute_source");
  return [song, each, dir, rate, mute, sameProject, kOther](Job& job) {
    job.setStatus("Rendering");
    sr::Options o = sr::defaultOptions(each.front());
    o.sampleRate = rate;
    o.cancel = &job.cancel;
    o.progress = [&job](double p) { job.progress.store(std::clamp(p, 0.0, 1.0)); };
    std::string e;
    bool cancelled = false;
    auto renders = std::make_shared<std::vector<sr::Rendered>>(sr::renderEach(*song, each, o, dir, &e, &cancelled));
    if (cancelled) return fail("cancelled in Gridline (nothing was changed)");
    if (renders->size() != each.size()) return fail(e.empty() ? "the files could not be written" : e);
    ToolResult r;
    r.changed = true;
    r.apply = [renders, mute, sameProject, kOther](Environment& env2) { return sameProject(env2) ? applyTracks(env2, *renders, mute) : fail(kOther); };
    return r;
  };
}

}  // namespace

void addRenderTools(std::vector<Tool>& v) {
  Tool t;
  t.name = "render_in_place";
  t.title = "render in place";
  t.description =
      "Turns parts of the song into audio clips, each rendered on its own, with its effects, into the project's Rendered folder. "
      "clips: each clip is replaced by an audio clip of its sound, in its place. tracks (playlist) or mixer (mixer tracks): each "
      "becomes one audio clip on a free track; the track goes on playing too unless mute_source is true. One undo step. "
      "Example: {\"clips\": [57]}, {\"tracks\": [3], \"mute_source\": true}";
  t.inputSchema = objSchema({{"clips", arrP("Clip ids", intP("clip id (get_playlist)", 1, 4294967295.0), 1000)},
                             {"tracks", arrP("Playlist tracks (1 = first)", intP("playlist track", 1, kMaxPlaylistTracks), 200)},
                             {"mixer", arrP("Mixer tracks", intP(kMixerD, 1, 999), 200)},
                             {"mute_source", boolP("tracks, mixer: mute what was rendered (default false)")},
                             {"wait", boolP("Wait for the result (default true). false: return a job number at once and poll get_job")}});
  t.readOnly = false;
  t.writesFiles = true;
  t.prepare = pRenderInPlace;
  v.push_back(std::move(t));
}

}  // namespace gl::mcp::detail
