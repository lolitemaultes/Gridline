// Gridline - K-483 / K-94: the song's video for assistants. set_video: its sound, its place, its lock and the song's own
// timecode, one undo step. separate_video_audio: the video's sounds as audio clips on new tracks under it, as the menu does
// it (engine/VideoSeparate.h): a job that writes the files beside the project and then changes the song in one undo step.
// No tool opens a video file: that is the user's to do in Gridline.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <set>
#include <thread>
#include "../engine/VideoSeparate.h"
#include "Document.h"
#include "McpInternal.h"
#include "Timecode.h"

namespace gl::mcp::detail {

namespace {

const char* const kNoVideo = "the song has no video: ask the user to open one in Gridline";

struct NamedRate {
  const char* name;
  tc::Rate rate;
};
const std::vector<NamedRate>& rates() {
  static const std::vector<NamedRate> r = [] {
    const char* const names[] = {"23.976", "24", "25", "29.97 drop", "29.97", "30", "48", "50", "59.94 drop", "59.94", "60", "72", "120"};
    std::vector<NamedRate> v;
    const auto& s = tc::standardRates();
    for (size_t i = 0; i < s.size() && i < sizeof names / sizeof *names; ++i) v.push_back({names[i], s[i]});
    return v;
  }();
  return r;
}

Json videoJson(const Song& s) {
  Json j = jobj({{"muted", jbool(s.video.muted)}, {"volumeDb", jnum(s.video.gainDb)}, {"inExports", jbool(s.video.inExports)}, {"locked", jbool(s.video.locked)},
                 {"startFrame", jnum(static_cast<double>(s.video.startFrame))}});
  if (const VideoSource* v = s.video.shown()) {
    j.object["name"] = jstr(v->name);
    if (!v->sounds.empty()) j.object["sound"] = jnum(s.video.sound + 1);
  }
  if (s.timecode.set) j.object["timecode"] = jstr(tc::format(s.timecode.rate, s.timecode.startFrame));
  return j;
}

ToolResult tSetVideo(Environment& env, const Json& a) {
  const Song& s = env.doc.song();
  const bool ofVideo = has(a, "mute") || has(a, "volume_db") || has(a, "sound") || has(a, "in_exports") || has(a, "lock") || has(a, "start_frame");
  if (!ofVideo && !has(a, "timecode") && !has(a, "fps")) return fail("nothing to change: give at least one setting");
  const VideoSource* v = s.video.shown();
  if (ofVideo && !v) return fail(kNoVideo);
  SongVideo n = s.video;
  SongTimecode t = s.timecode;
  if (has(a, "lock")) n.locked = argBool(a, "lock");
  if (has(a, "start_frame")) {
    if (s.video.locked && n.locked) return fail("the video is locked: it stays where it is (lock false unlocks it; ask the user first)");
    n.startFrame = std::llround(a.num("start_frame", 0));
  }
  if (has(a, "mute")) n.muted = argBool(a, "mute");
  if (has(a, "volume_db")) n.gainDb = static_cast<float>(std::clamp(a.num("volume_db", 0), static_cast<double>(video::kMinGainDb), static_cast<double>(video::kMaxGainDb)));
  if (has(a, "sound")) {
    const long long k = std::llround(a.num("sound", 1));
    if (k < 1 || k > static_cast<long long>(v->sounds.size()))
      return fail(v->sounds.empty() ? "the video has no sound" : "the video has " + std::to_string(v->sounds.size()) + (v->sounds.size() == 1 ? " sound" : " sounds"));
    n.sound = static_cast<int>(k - 1);
  }
  if (has(a, "in_exports")) {
    n.inExports = argBool(a, "in_exports");
    if (n.inExports && !n.exportable()) return fail(n.heard() ? "the video is muted: it is in no export" : "the video has no sound");
  }
  if (has(a, "timecode") && argStr(a, "timecode").empty()) {
    if (has(a, "fps")) return fail("an empty timecode removes the song's own: give no fps with it");
    t = SongTimecode{};
  } else if (has(a, "timecode") || has(a, "fps")) {
    if (!t.set && v) t.rate = v->rate;  // the picture's own rate, unless told otherwise
    const std::string was = tc::format(t.rate, t.startFrame);
    if (has(a, "fps")) {
      const std::string name = argStr(a, "fps");
      const auto it = std::find_if(rates().begin(), rates().end(), [&](const NamedRate& r) { return name == r.name; });
      if (it == rates().end()) return fail("no frame rate \"" + name + "\"");
      t.rate = it->rate;
    }
    const std::string text = has(a, "timecode") ? argStr(a, "timecode") : was;
    if (!tc::parse(t.rate, text, t.startFrame))
      return fail(has(a, "timecode") ? "no such timecode at this frame rate: \"" + text + "\" (hh:mm:ss:ff)" : "the song's start " + was + " does not exist at that frame rate: give timecode too");
    t.set = true;
  }
  if (n == s.video && t == s.timecode) return ok(videoJson(s), "the video is so already");
  env.doc.editSong("video", [&](Song& x) { x.video = n, x.timecode = t; });
  ToolResult r = ok(videoJson(env.doc.song()), "changed the video's settings");
  r.changed = true;
  return r;
}

std::string soundFolder(const Environment& env) {
  if (!env.renderedDir.empty()) return (std::filesystem::path(env.renderedDir).parent_path() / "Edited audio").string();
  if (env.projectPath.empty()) return {};
  return (std::filesystem::path(env.projectPath).parent_path() / "Edited audio").string();
}

JobWork pSeparate(Environment& env, const Json& a, std::string& err) {
  if (env.propose) {
    err = kNoFilesProposed;
    return nullptr;
  }
  const Song& s = env.doc.song();
  const VideoSource* v = s.video.shown();
  if (!v) return err = kNoVideo, nullptr;
  std::set<int> which;
  if (const Json* list = a.find("sounds")) {
    for (const Json& n : list->array) {
      const long long k = std::llround(n.number);
      if (k < 1 || k > static_cast<long long>(v->sounds.size())) return err = "the video has " + std::to_string(v->sounds.size()) + " sounds", nullptr;
      which.insert(static_cast<int>(k - 1));
    }
  } else {
    which.insert(s.video.sound);
  }
  if (which.empty()) return err = "no sounds given", nullptr;
  if (err = video::cannotSeparate(s, static_cast<int>(which.size())); !err.empty()) return nullptr;
  const std::string dir = soundFolder(env);
  if (dir.empty()) return err = "the project has no folder yet: ask the user to save it first", nullptr;
  std::vector<video::SeparateSound> sounds;
  for (int k : which) {
    video::SeparateSound x;
    x.sound = k, x.from = video::soundFile(v->fingerprint, k), x.name = video::separatedName(s.video, k);
    if (!x.from.ok()) return err = "the video's sound is not on this computer yet: open the project in Gridline, where it is made", nullptr;
    if (x.from.ready < x.from.frames) return err = "the video's sound is still being made: try again in a moment", nullptr;
    sounds.push_back(std::move(x));
  }
  if (const int64_t need = video::separatedMemory(sounds); need >= video::kAskFromBytes && !argBool(a, "large"))
    return err = "this sound needs " + std::to_string(need >> 20) + " MB of memory for as long as the project is open: ask the user, then send large true", nullptr;
  const uint64_t project = env.doc.projectEpoch();
  const std::string film = v->fingerprint;
  return [sounds, dir, project, film](Job& job) {
    job.setStatus("Writing the sound");
    video::SoundCopier copier(sounds, dir);
    while (!copier.done()) {
      if (job.cancel.load()) copier.cancel();
      job.progress.store(copier.progress());
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!copier.error().empty()) return fail(copier.error());
    if (copier.sounds().empty()) return fail("cancelled in Gridline (nothing was changed)");
    ToolResult r;
    r.changed = true;
    r.apply = [done = copier.sounds(), project, film](Environment& e) {
      const VideoSource* now = e.doc.song().video.shown();
      if (e.doc.projectEpoch() != project || !now || now->fingerprint != film) return fail("the song's video was replaced meanwhile: nothing was changed");
      std::vector<ObjectId> made;
      e.doc.editSong("separate audio", [&](Song& x) { made = video::separateVideoSounds(x, done); });
      if (made.empty()) return fail("Every Playlist track is in use.");
      Json ids = Json::makeArray(), files = Json::makeArray();
      for (ObjectId id : made) ids.array.push_back(jnum(id));
      for (const auto& d : done) files.array.push_back(jstr(d.file));
      return ok(jobj({{"clips", ids}, {"files", files}, {"video", videoJson(e.doc.song())}}), "separated the video's sound");
    };
    return r;
  };
}

}  // namespace

void addVideoTools(std::vector<Tool>& v) {
  std::vector<std::string> names;
  for (const NamedRate& r : rates()) names.push_back(r.name);
  Tool t;
  t.name = "set_video";
  t.title = "set the video";
  t.description =
      "Changes how the song's video plays (inspect \"song\" lists it under video): its sound (mute, volume, which one, in exports), "
      "its place and lock, and the song's own timecode, which the top bar and MIDI timecode count from. Muting is the usual step after "
      "its sound is separated. One undo step. Example: {\"mute\": false, \"volume_db\": -6}, {\"timecode\": \"01:00:00:00\", \"fps\": \"25\"}";
  t.inputSchema = objSchema({{"mute", boolP("Mute the video's own sound")},
                             {"volume_db", numP("Its volume in dB (-60 is silent)", video::kMinGainDb, video::kMaxGainDb)},
                             {"sound", intP("Which of its sounds plays (1 = first)", 1, static_cast<double>(video::kMaxSounds))},
                             {"in_exports", boolP("Whether exports of the whole song include its sound")},
                             {"lock", boolP("Keep the video where it is")},
                             {"start_frame", intP("Where its first picture sits, in its own frames from the song's start (negative: before it)", -100000000, 100000000)},
                             {"timecode", strP("The timecode of the song's start, hh:mm:ss:ff; \"\": none of its own", 16)},
                             {"fps", enumP("The timecode's frame rate (default: the video's)", names)}});
  t.readOnly = false;
  t.run = tSetVideo;
  v.push_back(std::move(t));

  Tool p;
  p.name = "separate_video_audio";
  p.title = "separate the video's audio";
  p.description =
      "Puts the video's own sound on a new audio track right under the video, as an audio clip that stays with the picture when the "
      "tempo or the video's place changes, and mutes the video. Without sounds: the one that plays. The file goes beside the project. "
      "One undo step. Example: {}, {\"sounds\": [1, 2]}";
  p.inputSchema = objSchema({{"sounds", arrP("Which of its sounds, one track each (1 = first)", intP("sound", 1, static_cast<double>(video::kMaxSounds)), static_cast<int>(video::kMaxSounds))},
                             {"large", boolP("Go on although it needs much memory (the user agreed)")},
                             {"wait", boolP("Wait for the result (default true). false: return a job number at once and poll get_job")}});
  p.readOnly = false;
  p.writesFiles = true;
  p.prepare = pSeparate;
  v.push_back(std::move(p));
}

}  // namespace gl::mcp::detail
