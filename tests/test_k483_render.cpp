// K-483: render_in_place for assistants (core/McpRender.cpp): clips replaced by their renders and tracks rendered to clips, as the
// menus do it, in one undo step; on a worker the change comes when the work is done and leaves alone what the user did meanwhile.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include "../src/core/Document.h"
#include "../src/core/Mcp.h"
#include "../src/core/Song.h"
#include "../src/engine/Render.h"
#include "Check.h"
#include "Hermetic.h"

using namespace gl;
using namespace gl::mcp;
namespace fs = std::filesystem;

namespace {

Json parseJ(const std::string& s) {
  Json j;
  parse(s, j);
  return j;
}

// One bar of a synth from beat 0 on track 1, the same pattern on track 3 from bar 3.
Song music(ObjectId& first, ObjectId& third) {
  Song s = makeEmptySong();
  s.tempo = 120;
  Channel ch;
  ch.id = s.allocateId(), ch.name = "Lead", ch.plugin = defaultPluginState("gl.synth");
  s.channels.push_back(ch);
  Pattern& p = s.patterns.front();
  Note n;
  n.start = 0, n.length = s.ppq * 2, n.pitch = 60, n.velocity = 100;
  p.notes[ch.id] = {n};
  auto add = [&](int track, Tick start) {
    Clip c;
    c.id = s.allocateId(), c.pattern = p.id, c.track = track, c.start = start;
    s.playlist.push_back(c);
    return c.id;
  };
  first = add(0, 0), third = add(2, s.ppq * 8);
  return s;
}

struct Fixture {
  Document doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  ObjectId first = kNoId, third = kNoId;
  int nextId = 1;
  explicit Fixture(const fs::path& dir) {
    doc.reset(music(first, third));
    env.projectPath = (dir / "song.gridline").string();
    env.renderRate = 48000;
    rpc("initialize", R"({"protocolVersion":"2025-06-18","clientInfo":{"name":"k483"}})");
  }
  Json rpc(const std::string& method, const std::string& params) {
    return parseJ(session.handle("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(nextId++) + ",\"method\":\"" + method + "\",\"params\":" + params + "}"));
  }
  Json call(const std::string& tool, const std::string& args) {
    const Json r = rpc("tools/call", "{\"name\":\"" + tool + "\",\"arguments\":" + args + "}");
    return r.find("result") ? *r.find("result") : r;
  }
  static bool failed(const Json& r) { return r.find("error") || (r.find("isError") && r.find("isError")->boolean); }
  static std::string text(const Json& r) {
    const Json* c = r.find("content");
    return c && !c->array.empty() ? c->array[0].text("text") : r.find("error") ? r.find("error")->text("message") : std::string();
  }
  // Waits for a job started with wait false, as the app's frames do.
  Json job(const Json& started) {
    const double id = started.find("structuredContent") ? started.find("structuredContent")->num("job", 0) : 0;
    for (int i = 0; i < 6000; ++i) {
      pollJobs(env);
      const Json r = call("get_job", "{\"job\": " + std::to_string(static_cast<int>(id)) + "}");
      const Json* d = r.find("structuredContent");
      if (d && d->text("state") != "running") return *d;
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
      env.limiter = RateLimiter{};
    }
    return {};
  }
};

std::string id(ObjectId i) { return std::to_string(i); }

float difference(const Song& a, const Song& b, Tick from, Tick to) {
  RenderJob j;
  j.sampleRate = 48000, j.scope = RenderScope::Range, j.start = from, j.end = to;
  const RenderResult x = renderAudio(a, j), y = renderAudio(b, j);
  float d = x.audio.data.size() == y.audio.data.size() ? 0.0f : 1.0f;
  for (size_t i = 0; i < std::min(x.audio.data.size(), y.audio.data.size()); ++i) d = std::max(d, std::fabs(x.audio.data[i] - y.audio.data[i]));
  return d;
}

}  // namespace

int main() {
  const fs::path dir = fs::path(gl::test::hermeticTestEnv("k483")) / "songs";
  fs::create_directories(dir);
  {  // clips
    Fixture f(dir);
    const Song before = f.doc.song();
    const size_t at = f.doc.history().position();
    const Json r = f.call("render_in_place", "{\"clips\": [" + id(f.first) + "]}");
    if (Fixture::failed(r)) std::printf("# %s\n", Fixture::text(r).c_str());
    const Song& s = f.doc.song();
    expect(!Fixture::failed(r) && !s.clip(f.first) && s.clip(f.third) && s.playlist.size() == 2, "the clip is replaced, the other one stays");
    const Clip& made = s.playlist.back();
    const Channel* ch = s.channel(made.source);
    expect(made.kind == ClipKind::Audio && made.track == 0 && made.start == 0 && made.length == before.clipLength(*before.clip(f.first)), "by an audio clip in its place");
    expect(ch && fs::path(ch->plugin.data).parent_path() == dir / "Rendered" && fs::exists(ch->plugin.data), "its file is in the project's Rendered folder");
    Song silent = before;
    for (Clip& c : silent.playlist) c.muted = true;
    expect(difference(before, s, 0, before.ppq * 4) < 1e-3f && difference(before, silent, 0, before.ppq * 4) > 0.01f, "and it sounds the same");
    expect(f.doc.history().position() == at + 1 && f.doc.history().undoLabel() == "AI: render in place", "one undo step, named as an assistant's");
    f.doc.undo();
    expect(f.doc.song() == before, "which takes it all back");
  }
  {  // tracks
    Fixture f(dir);
    const Song before = f.doc.song();
    Json r = f.call("render_in_place", R"({"tracks": [3]})");
    expect(!Fixture::failed(r) && f.doc.song().playlist.size() == 3 && f.doc.song().clip(f.third), "a track becomes a clip beside it");
    f.doc.undo();
    expect(f.doc.song() == before, "one undo step");
    r = f.call("render_in_place", R"({"tracks": [3], "mute_source": true})");
    const Song& s = f.doc.song();
    expect(!Fixture::failed(r) && (s.tracks[2].muted || s.clip(f.third)->muted), "mute_source: the track falls silent");
    expect(difference(before, s, before.ppq * 8, before.ppq * 12) < 1e-3f, "the song sounds the same");
  }
  {  // refusals: nothing changes, nothing is written
    const fs::path none = dir / "none";
    fs::create_directories(none);
    Fixture f(none);
    f.doc.editSong("lock", [](Song& x) { x.tracks[2].locked = true; });
    const Song before = f.doc.song();
    const auto refused = [&](const std::string& args, const std::string& say, const char* what) {
      const Json r = f.call("render_in_place", args);
      if (Fixture::text(r).find(say) == std::string::npos) std::printf("# %s\n", Fixture::text(r).c_str());
      expect(Fixture::failed(r) && Fixture::text(r).find(say) != std::string::npos && f.doc.song() == before && !fs::exists(none / "Rendered"), what);
    };
    refused("{}", "give one of", "nothing given");
    refused(R"({"clips": [1], "tracks": [1]})", "give one of", "two at once");
    refused(R"({"clips": [99999]})", "no clip with id", "a clip that is not there");
    refused("{\"clips\": [" + id(f.third) + "]}", "locked track", "a clip on a locked track");
    refused(R"({"tracks": [2]})", "nothing to render", "an empty track");
    f.env.propose = true;
    refused("{\"clips\": [" + id(f.first) + "]}", "proposed", "while changes are only proposed");
    f.env.propose = false, f.env.allowEdits = false;
    refused("{\"clips\": [" + id(f.first) + "]}", "switched off", "while changes are switched off");
    f.env.allowEdits = true, f.env.projectPath.clear();
    refused("{\"clips\": [" + id(f.first) + "]}", "save it first", "a project without a folder");
  }
  {  // on a worker: the user goes on meanwhile
    Fixture f(dir);
    f.env.jobs.background = true;
    const auto both = "{\"clips\": [" + id(f.first) + ", " + id(f.third) + "], \"wait\": false}";
    Json started = f.call("render_in_place", both);
    const Song before = f.doc.song();
    expect(!Fixture::failed(started) && f.doc.song() == before && f.doc.song().clip(f.first), "the song is not touched while it renders");
    f.doc.editSong("move", [&](Song& x) { x.clip(f.third)->start += x.ppq * 4; });
    Json done = f.job(started);
    const Json* res = done.find("result");
    expect(done.text("state") == "done" && res && res->num("leftAlone", 0) == 1, "a clip moved meanwhile is left alone, and said");
    expect(!f.doc.song().clip(f.first) && f.doc.song().clip(f.third) && f.doc.song().clip(f.third)->start == before.ppq * 12, "... the other one is replaced");
    f.doc.undo();
    expect(f.doc.song().clip(f.first) && f.doc.song().clip(f.third)->start == before.ppq * 12, "its undo keeps the user's own change");

    const auto one = "{\"clips\": [" + id(f.first) + "], \"wait\": false}";
    started = f.call("render_in_place", one);
    f.env.allowEdits = false;
    const Song now = f.doc.song();
    // (get_job reads: it works with changes switched off)
    done = f.job(started);
    expect(done.text("state") == "failed" && f.doc.song() == now, "changes switched off meanwhile: nothing changes");
    f.env.allowEdits = true;
    started = f.call("render_in_place", one);
    ObjectId a = kNoId, b = kNoId;
    f.doc.reset(music(a, b));
    const Song other = f.doc.song();
    done = f.job(started);
    expect(done.text("state") == "failed" && done.text("error").find("another project") != std::string::npos && f.doc.song() == other, "another project opened meanwhile stays as it is");
    f.env.jobs.cancelAll();
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
  return finish();
}
