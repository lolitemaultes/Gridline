// Gridline - K-94 V1: the song's video and timecode as project data. A project without a video saves as before; with
// one it saves, loads and compares every field; bad values are brought into range; frames sit on exact samples and a
// tempo change does not move them; edits undo; "collect", "data files" and "zip" never take the video along unasked
// and never tell the folder it is in; a collaborator gets everything but that folder and keeps their own copy's place.
#include <climits>
#include <filesystem>
#include <fstream>
#include <string>
#include "../src/core/HeldFeatures.h"
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/Document.h"
#include "core/HistoryTimeline.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/ProjectInterop.h"
#include "core/SongDiff.h"
#include "core/VideoTrack.h"
#include "core/Zip.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

void expect(bool ok, const std::string& name) { expect(ok, name.c_str()); }

SongVideo sample(const std::string& path) {
  SongVideo v;
  VideoSource s;
  s.path = path;
  s.name = "Night train v3.mov";
  s.size = 3400000000LL;
  s.fingerprint = "ab12cd34";
  s.width = 1920, s.height = 804;
  s.rate = {30000, 1001, true};
  s.frames = 107892;
  s.tcStart = 107892;
  s.sounds = {{"Dialogue", 6, 48000}, {"Effects", 2, 96000}};
  VideoSource old = s;
  old.path = path + ".old", old.name = "Night train v2.mov", old.fingerprint = "99", old.rate = {25, 1, false};
  v.sources = {old, s};
  v.active = 1;
  v.startFrame = -48;
  v.locked = true;
  v.muted = true, v.gainDb = -4.5f, v.sound = 1, v.inExports = true;
  return v;
}

Song withVideo(const std::string& path) {
  Song s = makeEmptySong();
  s.video = sample(path);
  s.timecode.set = true, s.timecode.rate = {30000, 1001, true}, s.timecode.startFrame = 107892;
  return s;
}

void testFile() {
  const Song plain = makeEmptySong();
  const std::string t = projectToText(plain);
  expect(t.find("\"video\"") == std::string::npos && t.find("\"timecode\"") == std::string::npos, "a song without a video saves no word of one");
  Song moved = plain;
  moved.video.locked = true, moved.video.startFrame = 12, moved.timecode.startFrame = 9;  // (nothing set: nothing to save)
  expect(projectToText(moved) == t, "... also when only its settings were touched");

  const Song s = withVideo("/videos/night train v3.mov");
  Song back;
  std::string err;
  expect(loadProjectText(projectToText(s), "", back, &err), "a project with a video loads (" + err + ")");
  expect(back.video == s.video, "every field of the video comes back");
  expect(back.timecode == s.timecode, "... and of the song's timecode");
  expect(back == s && plain != s, "a song with a video is not the same as one without");
  Song other = s;
  other.timecode.startFrame += 1;
  expect(other != s, "... nor with another start timecode");

  // the sound
  const std::string text = projectToText(s);
  expect(text.find("\"lane\"") == std::string::npos && text.find("videoRow") == std::string::npos, "the closed row is not written");
  Song loud = s;
  loud.video.muted = false, loud.video.gainDb = 0, loud.video.sound = 0, loud.video.inExports = false;
  for (VideoSource& v : loud.video.sources) v.sounds.clear();
  for (const char* key : {"\"muted\"", "\"gain\"", "\"sound\"", "\"sounds\"", "\"inExports\""}) {
    const Json jv = video::toJson(loud.video);
    expect(!jv.find(std::string(key).substr(1, std::string(key).size() - 2)), std::string("a video at its defaults writes no ") + key);
  }
  expect(s.video.heard() && s.video.heard()->name == "Effects" && !loud.video.heard() && !SongVideo{}.heard(), "the chosen sound is the one heard, a silent video has none");
  Json jb;
  jsonParse(R"({"sources":[{"name":"a","sounds":[7,{"channels":0,"rate":5},{"name":"x","channels":999,"rate":1e9},{"channels":6}]}],"gain":1e9,"sound":12,"muted":3})", jb);
  const SongVideo sb = video::fromJson(jb);
  expect(sb.sources.size() == 1 && sb.sources[0].sounds.size() == 3 && sb.sources[0].sounds[0].channels == 1 && sb.sources[0].sounds[0].rate == 1000 &&
             sb.sources[0].sounds[1].channels == video::kMaxChannels && sb.sources[0].sounds[1].rate == 768000 && sb.sources[0].sounds[2].rate == 48000,
         "a sound's bad values are brought into range");
  expect(sb.gainDb == video::kMaxGainDb && sb.sound == 2 && !sb.muted, "... and the volume and the choice");
  // the row
  Song open = s;
  open.videoRow = true;
  expect(open == s, "opening the row is no change of the song");
  Song openBack;
  expect(loadProjectText(projectToText(open), "", openBack, &err) && openBack.videoRow && !back.videoRow, "an open row is kept with the project, closed is the start");
  // a clip that keeps to the picture
  Song sc = s;
  Clip clip;
  Channel ch;
  ch.id = 9000, ch.plugin = defaultPluginState("gl.sampler");
  sc.channels.push_back(ch), sc.nextId = 9002;
  clip.source = 9000, clip.id = 9001, clip.kind = ClipKind::Audio, clip.withVideo = true, clip.length = 96;
  sc.playlist.push_back(clip);
  Song sk;
  expect(loadProjectText(projectToText(sc), "", sk, &err) && !sk.playlist.empty() && sk.playlist.back().withVideo, "a clip's hold on the picture is saved");
  sc.playlist.back().withVideo = false;
  expect(projectToText(sc).find("withVideo") == std::string::npos && sc != sk, "... written only when it has one, and compared");

  Json j;
  jsonParse(R"({"sources":[5,{"name":""},{"path":"C:\\films\\a.mov","width":-3,"height":1e12,"fps":[0,0],"dropFrame":true,"frames":-1,"size":-5},
                {"name":"b","fps":[60000,1001],"dropFrame":true,"frames":1e300,"timecode":-4}],"active":99,"start":-1e300,"locked":7})",
            j);
  const SongVideo bad = video::fromJson(j);
  expect(bad.sources.size() == 2, "sources without a name or path are left out");
  if (bad.sources.size() == 2) {
    const VideoSource &a = bad.sources[0], &b = bad.sources[1];
    expect(a.name == "a.mov" && a.width == 0 && a.height == video::kMaxSide && a.rate.num == 24 && a.rate.den == 1 && !a.rate.drop && a.frames == 0 && a.size == 0,
           "a source's bad values are brought into range");
    expect(b.rate.num == 60000 && b.rate.drop && b.frames > 0 && b.tcStart == 0, "... good ones beside them stay");
    expect(bad.active == 1 && !bad.locked && bad.startFrame < 0, "... and the video's own");
    // the largest values a file can give stay inside 64 bits
    SongVideo top = bad;
    top.startFrame = -bad.startFrame;
    const int64_t at = video::sampleOf(top, b.frames - 1, 384000);
    expect(at > 0 && video::frameAt(top, at, 384000) == b.frames - 1 && video::frameAt(top, at - 1, 384000) == b.frames - 2, "the last frame of the longest video still sits on its sample");
  }
  expect(video::fromJson(Json::makeObject()) == SongVideo{}, "a video without sources is none");
}

void testFrames() {
  int wrong = 0;
  for (const tc::Rate& r : tc::standardRates())
    for (int64_t sr : {44100, 48000, 88200, 96000, 192000})
      for (int64_t start : {-1000, -1, 0, 1, 777}) {
        SongVideo v;
        VideoSource s;
        s.name = "v", s.rate = r, s.frames = 3 * 3600 * 60 + 5;
        v.sources = {s};
        v.startFrame = start;
        for (int64_t f : {int64_t{0}, int64_t{1}, int64_t{2}, int64_t{999}, int64_t{1000}, int64_t{1001}, s.frames - 1}) {
          const int64_t at = video::sampleOf(v, f, sr);
          if (video::frameAt(v, at, sr) != f) ++wrong;
          if (video::frameAt(v, at - 1, sr) != f - 1) ++wrong;  // (before the first: -1)
        }
        if (video::frameAt(v, video::sampleOf(v, s.frames, sr), sr) != -1) ++wrong;
      }
  expect(wrong == 0, "every frame begins on one exact sample, from before the song's start to the end of three hours (" + std::to_string(wrong) + " wrong)");
  expect(video::frameAt(SongVideo{}, 5, 48000) == -1, "no video, no frame");

  Song view = withVideo("/v.mov");
  Document vd;
  vd.reset(view);
  vd.editSong("tempo", [](Song& x) { x.tempo = 61; });
  vd.patchSong([](Song& x) { x.videoRow = true; });
  vd.undo();
  expect(vd.song().videoRow && vd.song().tempo == view.tempo, "undo of another edit leaves the row open");
  vd.redo();
  expect(vd.song().videoRow, "... redo too");

  Song s = withVideo("/v.mov");
  const SongVideo before = s.video;
  Document d;
  d.reset(s);
  d.editSong("tempo", [](Song& x) { x.tempo = 61; });
  expect(d.song().video == before, "a tempo change leaves the video where it is in time");
  d.editSong("Move video", [](Song& x) { x.video.startFrame = 100; });
  d.editSong("Remove video", [](Song& x) { x.video = SongVideo{}; });
  d.undo();
  expect(d.song().video.startFrame == 100 && d.song().video.sources.size() == 2, "undo brings a removed video back");
  d.undo();
  expect(d.song().video == before, "... and its place");
  d.redo(), d.redo();
  expect(d.song().video.empty(), "redo takes it away again");
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void testExports() {
  const std::string dir = tmpDir("k094_video_model");
  const std::string home = dir + "/Sam Private";
  fs::create_directories(home);
  const std::string file = home + "/night train v3.mov";
  std::ofstream(file, std::ios::binary) << std::string(300000, 'v');
  Song s = withVideo(file);
  expect(referencedFiles(s).empty() && missingFiles(s).empty(), "the video is not among the files that travel with a project");

  Song c = s;
  const CollectReport col = collectFiles(c, dir + "/collected");
  expect(col.error.empty() && col.copied == 0 && c.video == s.video, "Collect leaves the video where it is");

  const CollectReport data = exportProjectDataFiles(s, dir + "/data", "Night train");
  Song in;
  std::string err;
  expect(data.error.empty() && data.unpacked.empty() && loadProject(dir + "/data/Night train.gridline", in, &err), "the data files export loads (" + err + ")");
  expect(in.video.sources.size() == 2 && in.video.sources[1].path.empty() && in.video.sources[1].name == s.video.sources[1].name && in.video.startFrame == -48,
         "... knows the video by name, and not its folder");
  expect(s.video.sources[1].path == file, "... the open song keeps it");
  // opened elsewhere: found beside the project by name and size, else unknown
  const std::string beside = dir + "/data/" + s.video.sources[1].name;
  for (const size_t bytes : {size_t{299999}, size_t{300000}}) {
    Song named = s;
    named.video.sources[1].size = 300000;
    exportProjectDataFiles(named, dir + "/data", "Night train");
    std::ofstream(beside, std::ios::binary) << std::string(bytes, 'v');
    Song x;
    loadProject(dir + "/data/Night train.gridline", x, &err);
    const std::string at = x.video.sources.size() == 2 ? x.video.sources[1].path : "?";
    expect(bytes == 300000 ? fs::exists(at) && fs::path(at).filename() == fs::path(beside).filename() : at.empty(),
           bytes == 300000 ? "the same video beside the project is found (" + at + ")" : "a file of its name and another size is not taken for it");
  }

  for (const bool with : {false, true}) {
    const std::string zip = dir + (with ? "/with.zip" : "/without.zip");
    const CollectReport rep = exportZippedProject(s, zip, "Night train", nullptr, with);
    std::string project;
    Song z;
    const std::string to = dir + (with ? "/zw" : "/zo");
    fs::create_directories(to);
    expect(rep.error.empty() && rep.unpacked.empty() && unpackZippedProject(zip, to, project, &err) && loadProject(project, z, &err), "a zipped project loads (" + err + ")");
    const std::string text = projectToText(z);
    expect(!contains(text, "Sam Private") && z.video.sources.size() == 2, "... never tells the video's folder");
    const std::string at = z.video.sources.size() == 2 ? z.video.sources[1].path : "?";
    if (!with) expect(at.empty() && fs::file_size(zip) < 200000, "... leaves the video out unless asked");
    else expect(!at.empty() && samePath(fs::path(at).parent_path().string(), to + "/Video") && fs::exists(at) && fs::file_size(at) == 300000, "... and takes it along when asked (" + at + ")");
  }
}

struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  explicit Pair(uint32_t seed) : net(seed) {
    a.label = "Alex", b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.folder = tmpDir("k094_video_a"), b.folder = tmpDir("k094_video_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
  }
  void sync() { settle(net, {&a, &b}, clock); }
};

void testCollab() {
  Pair t(94);
  const std::string mine = "/media/alex private/night train v3.mov";
  t.a.doc.editSong("Open video", [&](Song& s) { s.video = sample(mine), s.timecode = withVideo("").timecode; });
  t.sync();
  const auto theirs = [&]() -> const SongVideo& { return t.b.doc.song().video; };
  SongVideo want = sample(mine);
  video::dropFolders(want);
  expect(theirs() == want && t.b.doc.song().timecode == t.a.doc.song().timecode, "a collaborator gets the video's details and the timecode, not its folder");
  expect(t.a.doc.song().video == sample(mine), "... and this side keeps its place");
  if (theirs().sources.size() != 2) return;
  const std::string own = "/media/sam/copy.mov";
  t.b.doc.editSong("Find video", [&](Song& s) { s.video.sources[1].path = own; });
  t.sync();
  expect(t.a.doc.song().video.sources[1].path == mine, "their copy's place stays with them");
  t.a.doc.editSong("Move video", [](Song& s) { s.video.startFrame = 240, s.video.locked = false; });
  t.sync();
  expect(theirs().startFrame == 240 && !theirs().locked && theirs().sources[1].path == own, "a move reaches them, and their copy's place stays");
  t.b.doc.editSong("Lock video", [](Song& s) { s.video.locked = true; });
  t.sync();
  expect(t.a.doc.song().video.locked && t.a.doc.song().video.startFrame == 240 && t.a.doc.song().video.sources[1].path == mine, "... and theirs reaches this side");
  // sound shared, the row each one's own
  t.a.doc.patchSong([](Song& s) { s.videoRow = true; });
  t.a.doc.editSong("Unmute video", [](Song& s) { s.video.muted = false, s.video.gainDb = 3; });
  t.sync();
  expect(!theirs().muted && theirs().gainDb == 3 && !t.b.doc.song().videoRow, "mute and volume reach them, the open row does not");
  t.b.doc.editSong("Mute video", [](Song& s) { s.video.muted = true; });
  t.sync();
  expect(t.a.doc.song().video.muted && t.a.doc.song().videoRow, "their mute reaches this side and its row stays open");
  t.a.doc.undo();
  expect(t.a.doc.song().videoRow, "... also through an undo");
  t.a.doc.redo();
  t.sync();
  t.a.doc.editSong("Remove video", [](Song& s) { s.video = SongVideo{}, s.timecode = SongTimecode{}; });
  t.sync();
  expect(theirs().empty() && !t.b.doc.song().timecode.set, "removed for both");
}

// What the version list and a proposed change say about the video.
void testDiff() {
  const Song none = makeEmptySong();
  Song one = none;
  one.video = sample("/films/a.mov");
  auto says = [](const Song& a, const Song& b, const std::string& version, const std::string& line) {
    const std::string d = history::diffSummary(a, b);
    const auto l = songDiff(a, b);
    if (d != version || l.size() != 1 || l[0] != line) std::printf("# \"%s\" / %zu \"%s\"\n", d.c_str(), l.size(), l.empty() ? "" : l[0].c_str());
    expect(d == version && l.size() == 1 && l[0] == line, "differences: " + version);
  };
  says(none, one, "video added", "Video 'Night train v3.mov' added");
  says(one, none, "video removed", "Video 'Night train v3.mov' removed");
  Song b = one;
  VideoSource& shown = b.video.sources[static_cast<size_t>(b.video.active)];
  shown.name = "v4.mov", shown.fingerprint = "other";
  says(one, b, "another video", "Video 'Night train v3.mov' -> 'v4.mov'");
  b = one;
  b.video.startFrame += 12;
  says(one, b, "video moved by +12 frames", "Video moved by +12 frames");
  b.video.startFrame = one.video.startFrame - 1;
  says(one, b, "video moved by -1 frame", "Video moved by -1 frame");
  b = one;
  b.video.locked = !b.video.locked;
  says(one, b, "video settings", "Video settings changed");
  b = one;
  b.video.muted = !one.video.muted;
  says(one, b, "video unmuted", "Video unmuted");
  says(b, one, "video muted", "Video muted");
  b = one;
  b.video.gainDb = 2;
  says(one, b, "video volume +2.0 dB", "Video volume +2.0 dB");
  b.video.gainDb = video::kMinGainDb;
  says(one, b, "video volume silent", "Video volume silent");
  b = one;
  b.video.sound = 0;
  says(one, b, "video sound \"Dialogue\"", "Video sound \"Dialogue\"");
  b = one;
  b.video.inExports = false;
  says(one, b, "video sound left out of exports", "Video sound left out of exports");
  says(b, one, "video sound in exports", "Video sound in exports");
  b = one;
  b.timecode.set = true, b.timecode.startFrame = 86400;
  says(one, b, "song timecode", "Song timecode changed");
}

}  // namespace

int main() {
  held::offerVideoForDevelopment();  // held back from 0.8.0 (core/HeldFeatures.h): this test checks it
  testFile();
  testFrames();
  testExports();
  testCollab();
  testDiff();
  return finish();
}
