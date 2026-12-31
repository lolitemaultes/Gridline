// Gridline — K-643: a file path that arrives in a shared session names no file here. In-process collaborators
// (tests/collab/CollabSim.h), one of them with a changed client that puts full paths into the shared project:
//  * in a built-in plugin's data (plain, nested, encoded, a folder, a network place, an old Windows place, a way up
//    out of the folder), in a kept stand-in record, a checkpoint, the Track Receipt, the list of folded files and a
//    multisample map: each shows as a missing file by its bare name;
//  * nothing of the file joins the project or reaches the other computer: not after an edit of that channel, an
//    undo, a restored checkpoint, a conflict preview, or closing and opening the project again;
//  * the project folder itself is no source of trust: a planted list of places, a changed project file, a link;
//  * only kinds of file a built-in plugin loads join the project;
//  * and what must keep working: a sample added here reaches the others, a relinked one too, and a missing file of
//    one's own keeps its place on this computer and joins when it is back.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "collab/CollabSim.h"
#include "core/HistoryTimeline.h"
#include "core/Project.h"
#include "core/ProjectInterop.h"
#include "core/SfzMap.h"
#include "core/SfzText.h"
#include "core/Update.h"
#include "core/WavWriter.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;
namespace fs = std::filesystem;

namespace {

const std::string kMark = "PRIVATE-";
std::string priv;  // a folder of Alex's that is not part of any project

void put(const std::string& path, const std::string& text) {
  fs::create_directories(fs::path(path).parent_path());
  std::ofstream(path, std::ios::binary) << text;
}

std::string textOf(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

// Files under `folder` (its Audio folder and everything beside it) that hold a private file's content or its hash.
std::string leaked(const std::string& folder) {
  std::string out;
  std::vector<std::string> hashes;
  std::error_code ec;
  for (const auto& e : fs::recursive_directory_iterator(priv, ec))
    if (e.is_regular_file()) hashes.push_back(update::sha256File(e.path().string()));
  for (const auto& e : fs::recursive_directory_iterator(folder, ec)) {
    if (!e.is_regular_file()) continue;
    const std::string t = textOf(e.path().string()), name = e.path().filename().string();
    bool hit = t.find(kMark) != std::string::npos;
    for (const std::string& h : hashes) hit = hit || name.find(h) != std::string::npos || t.find(h) != std::string::npos;
    if (hit) out += name + " ";
  }
  return out;
}

std::string writeTestWav(const std::string& path, int seconds, float freq) {
  AudioBuffer buf(2, static_cast<size_t>(44100 * seconds));
  for (size_t i = 0; i < buf.frames; ++i) buf.plane(0)[i] = buf.plane(1)[i] = 0.3f * std::sin(6.2831853f * freq * static_cast<float>(i) / 44100.0f);
  writeWav(path, buf, 44100, 16);
  return path;
}

struct Pair {
  Clock clock;
  Net net{643};
  Peer a, b;  // Alex (this computer), Sam (the changed client)
  ObjectId ch = 0, other = 0;
  uint64_t seq = 0;
  explicit Pair(const std::string& name, const std::string& type = "gl.sampler") {
    a.label = "Alex", b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    ch = a.doc.addChannel("Kick", type);
    other = a.doc.addChannel("Lead", "gl.synth");
    a.folder = tmpDir("k643_" + name + "_a");
    b.folder = tmpDir("k643_" + name + "_b");
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock));
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s));
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
  }
  std::vector<Peer*> all() { return {&a, &b}; }
  void sync() { settle(net, all(), clock); }
  void rest(double sec = 3.0) { run(net, all(), clock, sec); }
  // Sam's changed client writes `value` at `path` of the shared project: signed as Sam's, seen by both.
  void write(Path path, Json value, bool there = false) {
    Op op;
    op.kind = there ? OpKind::Set : OpKind::Ins;
    op.t = Hlc::fromMs(clock.ms + 1 + seq++);
    op.path = std::move(path);
    op.value = std::move(value);
    Batch m;
    m.site = b.s->site();
    const VersionVector& vv = b.s->versionVector();
    m.seq = (vv.count(m.site) ? vv.at(m.site) : 0) + 1;
    m.deps = vv;
    m.name = "Sam";
    m.ops = {op};
    m.signWith(b.id);
    Message msg;
    msg.head.object["m"] = Json::makeString("batches");
    Json list = Json::makeArray();
    list.array.push_back(Json::makeString(m.text()));
    msg.head.object["b"] = std::move(list);
    const std::string bytes = msg.encode();
    a.s->receive(b.s->site(), kStreamControl, bytes);
    b.s->receive(a.s->site(), kStreamControl, bytes);
  }
  Path plug(const std::string& field) const { return {"song", "channels", "#" + std::to_string(ch), "plugin", field}; }
  void data(const std::string& v, bool there = false) {
    write(plug("data"), Json::makeString(v), there);
    rest();
  }
  const PluginState& state(const Peer& p) const {
    static const PluginState none;
    const Channel* c = p.doc.song().channel(ch);
    return c ? c->plugin : none;
  }
  void edit() {  // what Alex does next on that channel
    a.doc.editChannel(ch, "gain", [](Channel& c) { c.gain = c.gain > 0.5f ? 0.4f : 0.9f; });
    sync();
    rest(1.0);
  }
  bool reopen() {
    if (a.s) net.disconnect(&a, &b);
    a.s.reset();
    a.doc.reset(makeEmptySong());
    std::string err;
    a.s = Session::open(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    if (!a.s) {
      std::printf("# open: %s\n", err.c_str());
      return false;
    }
    net.wire(&a);
    net.connect(&a, &b);
    sync();
    rest(1.0);
    return true;
  }
  void nothingLeaked(const std::string& what) {
    std::string at = leaked(a.folder) + leaked(b.folder);
    const std::string song = songToJson(a.doc.song(), false).is(Json::Type::Object) ? jsonCompact(songToJson(a.doc.song(), false)) : "";
    if (!at.empty()) std::printf("# %s: found in %s\n", what.c_str(), at.c_str());
    expect(at.empty(), (what + ": nothing of it is in the project or at the other computer").c_str());
    expect(song.find(priv) == std::string::npos, (what + ": the song here names no place of this computer").c_str());
  }
};

std::string hexOf(const std::string& s) {
  static const char k[] = "0123456789abcdef";
  std::string out;
  for (char c : s) out += k[static_cast<unsigned char>(c) >> 4], out += k[static_cast<unsigned char>(c) & 15];
  return out;
}
std::string quoted(const std::string& s) { return jsonCompact(Json::makeString(s)); }

// ---------------------------------------------------------------- plugin data

void testPluginData() {
  struct Case {
    std::string what, type, sent, here;
  };
  const std::string wav = priv + "/memo.wav";
  std::string up;
  for (int i = 0; i < 24; ++i) up += "../";
  const std::vector<Case> cases = {
      {"an audio file", "gl.sampler", wav, "memo.wav"},
      {"another file", "gl.sampler", priv + "/id_rsa", "id_rsa"},
      {"a folder", "gl.amprack", "cabdir=" + priv + "/docs", "cabdir=docs"},
      {"a network place", "gl.sampler", "\\\\server\\share\\memo.wav", "memo.wav"},
      {"a network place, slashes", "gl.sampler", "//server/share/memo.wav", "memo.wav"},
      {"a Windows place", "gl.sampler", "C:\\Users\\someone\\memo.wav", "memo.wav"},
      {"a Windows place on the drive's own folder", "gl.sampler", "C:memo.wav", "memo.wav"},
      {"a way up", "gl.sampler", up + wav.substr(1), "memo.wav"},
      {"a way up through Audio", "gl.sampler", "Audio/" + up + wav.substr(1), "memo.wav"},
      {"no name", "gl.sampler", priv + "/..", "file"},
      {"a prefix", "gl.sampler", "file:" + wav, "file:memo.wav"},
      {"an encoded name", "gl.slicer", wav + "\nfile " + hexOf(wav), "memo.wav\nfile " + hexOf("memo.wav")},
      {"a plugin inside a plugin", "gl.patcher", "{\"nodes\":[{\"type\":\"gl.sampler\",\"data\":" + quoted(wav) + "}]}",
       "{\"nodes\":[{\"type\":\"gl.sampler\",\"data\":\"memo.wav\"}]}"},
  };
  for (const Case& c : cases) {
    Pair t("data", c.type);
    const uint64_t before = t.a.s->corrections();
    t.data(c.sent);
    if (t.state(t.a).data != c.here) std::printf("# %s: %s\n", c.what.c_str(), t.state(t.a).data.c_str());
    expect(t.state(t.a).data == c.here, (c.what + ": shows by its bare name").c_str());
    expect(t.a.s->corrections() == before, (c.what + ": the change alone and the whole project give the same song").c_str());
    t.edit();
    t.nothingLeaked(c.what + ", after an edit of the channel");
    t.a.doc.undo();
    t.sync();
    t.a.doc.redo();
    t.sync();
    t.nothingLeaked(c.what + ", after undo and redo");
  }
  for (const Case& c : cases) {
    Pair t("data2", c.type);
    t.data(c.sent);
    expect(t.reopen() && t.state(t.a).data == c.here, (c.what + ": after opening the project again").c_str());
    t.nothingLeaked(c.what + ", opened again without an edit");
    t.edit();
    t.nothingLeaked(c.what + ", opened again and edited");
  }
  {  // Over a sample of Alex's own: Alex's undo gives Alex's file, not the named one.
    Pair t("over");
    const std::string mine = tmpDir("k643_mine") + "/mine.wav";
    writeTestWav(mine, 1, 220.0f);
    t.a.doc.editChannel(t.ch, "sample", [&](Channel& c) { c.plugin.data = mine; });
    t.sync();
    const std::string own = t.state(t.a).data;
    t.data(wav, true);
    expect(samePath(fs::path(own).parent_path().string(), t.a.folder + "/Audio") && t.state(t.a).data == "memo.wav", "over a sample of one's own: the bare name");
    t.edit();
    t.a.doc.undo();
    t.a.doc.undo();
    t.sync();
    t.nothingLeaked("over a sample of one's own, after undo");
  }
}

void testElsewhere() {
  const std::string wav = priv + "/memo.wav";
  {  // the record a stand-in keeps of the plugin it stands for (without parameters)
    Pair t("orig");
    Json o = Json::makeObject();
    o.object["type"] = Json::makeString("gl.sampler");
    o.object["data"] = Json::makeString(wav);
    t.write(t.plug("original"), o);
    t.rest();
    expect(t.state(t.a).original.find(priv) == std::string::npos, "a stand-in's record: no place in it");
    t.edit();
    t.nothingLeaked("a stand-in's record");
  }
  {  // a channel that arrives new (the whole project is read again)
    Pair t("whole");
    Json j = songToJson(t.a.doc.song(), false);
    Json c = j.object["channels"].array[0];
    const long long id = 640001;
    c.object["id"] = Json::makeNumber(static_cast<double>(id));
    c.object["name"] = Json::makeString("Planted");
    c.object["plugin"].object["data"] = Json::makeString(wav);
    t.write({"song", "channels", "#" + std::to_string(id)}, c);
    t.rest();
    const Channel* got = t.a.doc.song().channel(static_cast<ObjectId>(id));
    expect(got && got->plugin.data == "memo.wav", "a new channel: shows by its bare name");
    if (got) t.a.doc.editChannel(static_cast<ObjectId>(id), "gain", [](Channel& x) { x.gain = 0.3f; });
    t.sync();
    t.nothingLeaked("a new channel");
  }
  {  // a checkpoint
    Pair t("cp");
    Song then = t.a.doc.song();
    then.channel(t.ch)->plugin.data = wav;
    then.channels[1].plugin.data = "";
    Json cp = Json::makeObject();
    cp.object["id"] = Json::makeString("cp1");
    cp.object["name"] = Json::makeString("Before the drop");
    cp.object["snapshotJson"] = Json::makeString(jsonCompact(songToJson(then, false)));
    Json list = Json::makeArray();
    list.array.push_back(cp);
    t.write({"song", "historyCheckpoints"}, list);
    t.rest();
    expect(t.a.doc.song().historyCheckpoints.size() == 1, "a checkpoint of the other member arrives");
    t.nothingLeaked("a checkpoint");
    t.edit();
    std::string err;
    expect(history::restoreCheckpoint(t.a.doc, "cp1", &err, t.a.folder), "the checkpoint is restored");
    t.sync();
    expect(t.state(t.a).data == "memo.wav", "a restored checkpoint: shows by its bare name");
    t.edit();
    t.nothingLeaked("a restored checkpoint");
    expect(t.reopen(), "a checkpoint: the project opens again");
    expect(history::restoreCheckpoint(t.a.doc, "cp1", &err, t.a.folder), "the checkpoint is restored after that");
    t.sync();
    t.nothingLeaked("a checkpoint restored after opening again");
  }
  {  // the Track Receipt: a key there is looked up by the file's content
    Pair t("receipt");
    Json r;
    jsonParse("{\"files\":{" + quoted(wav) + ":{\"ticked\":1}},\"v\":1}", r);
    t.write({"song", "trackReceipt"}, r);
    t.rest();
    expect(t.a.doc.song().trackReceipt.find("memo.wav") != std::string::npos && t.a.doc.song().trackReceipt.find(priv) == std::string::npos,
           "the Track Receipt: the bare name");
    std::string edited = t.a.doc.song().trackReceipt;
    if (const size_t at = edited.find("\"ticked\":1"); at != std::string::npos) edited.replace(at, 10, "\"ticked\":0");
    t.a.doc.editSong("Track Receipt", [&](Song& s) { s.trackReceipt = edited; });
    t.sync();
    t.nothingLeaked("the Track Receipt, after an edit of it");
  }
  {  // the files played folded
    Pair t("fold");
    t.a.doc.editSong("surround", [](Song& s) { s.surround.layout = SurroundLayout::S51; });
    t.sync();
    Json l = Json::makeArray();
    l.array.push_back(Json::makeString(wav));
    t.write({"song", "surround", "foldFiles"}, l);
    t.rest();
    t.nothingLeaked("the folded files");
  }
  {  // a side of a conflict, looked at and kept
    Pair t("conflict");
    t.net.disconnect(&t.a, &t.b);
    t.rest(0.2);
    const std::string mine = tmpDir("k643_mine2") + "/mine.wav";
    writeTestWav(mine, 1, 330.0f);
    t.a.doc.editChannel(t.ch, "sample", [&](Channel& c) { c.plugin.data = mine; });
    t.rest(0.2);
    t.clock.ms += 60000;
    t.write(t.plug("data"), Json::makeString(wav));
    t.net.connect(&t.a, &t.b);
    t.sync();
    const auto open = t.a.s->conflicts().open();
    expect(open.size() == 1, "a conflict over the sample opens");
    if (!open.empty()) {
      const std::string obj = open[0]->object;
      expect(t.a.s->preview(obj, t.b.s->site()) && t.state(t.a).data == "memo.wav", "the other side of a conflict: shows by its bare name");
      t.rest(1.0);
      t.a.s->endPreview();
      std::string err;
      expect(t.a.s->resolve(obj, t.b.s->site(), &err), "the other side is kept");
      t.sync();
      t.edit();
      t.nothingLeaked("the other side of a conflict");
    }
  }
}

// A map names its samples: one that arrived plays only what lies beside it.
void testMaps() {
  Pair t("map", "gl.multisampler");
  put(priv + "/part.txt", "<region> sample=" + priv + "/memo.wav key=61\n");
  const std::string text = "<control> default_path=" + priv + "/ \n<region> sample=memo.wav key=60\n<region> sample=" + priv + "/memo.wav key=62\n#include \"" + priv +
                           "/part.txt\"\n<region> sample=C:memo.wav key=63\n<effect> tdfir_impulse=" + priv + "/memo.wav\n";
  const std::string tmp = tmpDir("k643_sfz") + "/m.sfz";
  put(tmp, text);
  const std::string rel = "Audio/" + update::sha256File(tmp) + ".sfz";
  put(t.b.folder + "/" + rel, text);
  t.data("sfz | " + rel);
  const std::string got = t.a.folder + "/" + rel;
  expect(fs::exists(got), "a map of the other member arrives");
  sfz::Expanded ex;
  expect(sfz::expand(got, ex) && ex.included.empty(), "a map that arrived pulls in no other file");
  expect(ex.text.find('/') == std::string::npos && ex.text.find('\\') == std::string::npos && ex.text.find("C:") == std::string::npos,
         "a map that arrived names nothing outside its folder");
  expect(sfzBundle(got).members.empty(), "a map that arrived brings nothing of this computer");
  sfz::Expanded own;
  expect(sfz::expand(tmp, own) && own.included.size() == 1 && own.text.find(priv) != std::string::npos, "a map of one's own reads as before");
}

// ---------------------------------------------------------------- the project folder

void testFolder() {
  const std::string wav = priv + "/memo.wav";
  {
    Pair t("places");
    t.data("memo.wav");
    put(t.a.folder + "/.gridline-collab/away.json", "{\"memo.wav\":" + quoted(wav) + "}");
    expect(t.reopen() && t.state(t.a).data == "memo.wav", "a list of places planted in the project folder is not used");
    t.edit();
    t.nothingLeaked("a planted list of places");
  }
  {  // a link in Audio/ to a file somewhere else (a file system without links has nothing to test here)
    Pair t("link");
    const std::string rel = "Audio/" + update::sha256File(wav) + ".wav";
    std::error_code ec;
    fs::create_symlink(wav, t.a.folder + "/" + rel, ec);
    if (!ec) {
      t.data(rel);
      expect(!fs::exists(t.b.folder + "/" + rel), "a link in the project's Audio folder is not followed when a file is sent");
      fs::remove(t.a.folder + "/" + rel, ec);
    }
  }
  {
    Pair t("file");
    t.rest(8.0);  // (the project file is written)
    const std::string file = t.a.s->projectFile();
    t.net.disconnect(&t.a, &t.b);
    t.a.s.reset();
    Song s;
    std::string err;
    expect(loadProject(file, s, &err), "the project file reads");
    s.channel(t.ch)->plugin.data = wav;
    s.channel(t.ch)->name = "Changed outside";
    expect(saveProject(file, s, &err), "(it is changed by another program)");
    const bool open = t.reopen();
    const Channel* c = t.a.doc.song().channel(t.ch);
    expect(open && c && c->name == "Changed outside", "an outside change of the project file joins");
    expect(t.state(t.a).data == "memo.wav", "a place written into the project file shows by its bare name");
    t.edit();
    t.nothingLeaked("a place written into the project file");
  }
}

// ---------------------------------------------------------------- what keeps working

void testOwnFiles() {
  Pair t("own");
  const std::string dir = tmpDir("k643_own"), mine = dir + "/mine.wav";
  writeTestWav(mine, 1, 440.0f);
  const std::string rel = "Audio/" + update::sha256File(mine) + ".wav";
  t.a.doc.editChannel(t.ch, "sample", [&](Channel& c) { c.plugin.data = mine; });
  t.sync();
  t.rest();
  expect(fs::exists(t.b.folder + "/" + rel) && samePath(t.state(t.b).data, t.b.folder + "/" + rel), "a sample added here reaches the other computer");
  // A missing one that arrived is relinked here: it reaches the other as well.
  t.data(priv + "/memo.wav", true);
  expect(t.state(t.a).data == "memo.wav", "(a missing file)");
  const std::string found = dir + "/found.wav";
  writeTestWav(found, 1, 550.0f);
  t.a.doc.editChannel(t.ch, "relink", [&](Channel& c) { c.plugin.data = found; });
  t.sync();
  t.rest();
  const std::string rel2 = "Audio/" + update::sha256File(found) + ".wav";
  expect(fs::exists(t.b.folder + "/" + rel2) && samePath(t.state(t.b).data, t.b.folder + "/" + rel2), "a relinked sample reaches the other computer");
  // One's own missing file: its place stays known on this computer, also after opening again, and it joins when it is back.
  const std::string late = dir + "/late.wav";
  t.a.doc.editChannel(t.ch, "sample", [&](Channel& c) { c.plugin.data = late; });
  t.sync();
  expect(t.state(t.b).data == "late.wav" && t.state(t.a).data == late, "a missing file of one's own: its place here, its name there");
  expect(t.reopen() && t.state(t.a).data == late, "and after opening again");
  bool told = false;
  for (const auto& e : fs::recursive_directory_iterator(t.a.folder))
    if (e.is_regular_file() && e.path().extension() == ".json" && textOf(e.path().string()).find(dir) != std::string::npos) told = true;
  expect(!told, "its place is not written into the project folder's own records");
  t.a.doc.editSong("surround", [&](Song& x) {
    x.surround.layout = SurroundLayout::S51;
    x.surround.foldFiles = {late};
  });
  history::saveCheckpoint(t.a.doc, "With the missing file");
  t.sync();
  t.a.s->saveNow();
  const std::string onDisk = textOf(t.a.s->projectFile());
  if (const size_t at = onDisk.find(dir); at != std::string::npos) std::printf("# %s\n", onDisk.substr(at > 200 ? at - 200 : 0, 400).c_str());
  expect(onDisk.find("late.wav") != std::string::npos && onDisk.find(dir) == std::string::npos, "the project file names it by its bare name, not its place");
  expect(jsonCompact(t.b.s->replica().materialize({"song"})).find(dir) == std::string::npos, "nor does the shared project, its checkpoints and folded files");
  expect(t.state(t.a).data == late && t.a.doc.song().surround.foldFiles == std::vector<std::string>{late}, "and the open song keeps its place");
  expect(t.reopen() && t.state(t.a).data == late, "which it still has after opening again");
  writeTestWav(late, 1, 660.0f);
  expect(t.reopen(), "(opened once more)");
  t.rest();
  const std::string rel3 = "Audio/" + update::sha256File(late) + ".wav";
  expect(fs::exists(t.b.folder + "/" + rel3) && samePath(t.state(t.b).data, t.b.folder + "/" + rel3), "it joins the project when it is there again");
}

// A project folder an earlier version made: the shared project and the project file name a file of one's own by its
// full place, with that version's list of places beside it or without.
void testOlderFolder() {
  for (const bool listed : {true, false}) {
    const std::string what = listed ? "an earlier version's folder" : "an earlier version's folder without a list";
    Pair t(listed ? "older" : "older2");
    const std::string dir = tmpDir("k643_older"), mine = dir + "/horn.wav";
    writeTestWav(mine, 1, 470.0f);
    t.data(mine);
    t.a.s->saveNow();
    const std::string file = t.a.s->projectFile();
    t.net.disconnect(&t.a, &t.b);
    t.a.s.reset();
    Song s;
    std::string err;
    expect(loadProject(file, s, &err), (what + ": (its project file reads)").c_str());
    s.channel(t.ch)->plugin.data = mine;
    expect(saveProject(file, s, &err), (what + ": (as that version wrote it)").c_str());
    put(t.a.folder + "/.gridline-collab/written.txt", update::sha256File(file));
    if (listed) put(t.a.folder + "/.gridline-collab/away.json", "{\"horn.wav\":" + quoted(mine) + "}");
    expect(t.reopen() && t.a.s->ready(), (what + ": opens").c_str());
    expect(t.state(t.a).data == "horn.wav" && t.state(t.b).data == "horn.wav", (what + ": the file shows as missing, by its name").c_str());
    // File > Locate missing samples...
    t.a.doc.editSong("relink samples", [&](Song& x) { relinkFiles(x, {{"horn.wav", mine}}); });
    t.sync();
    t.rest();
    const std::string rel = "Audio/" + update::sha256File(mine) + ".wav";
    expect(samePath(t.state(t.a).data, t.a.folder + "/" + rel) && samePath(t.state(t.b).data, t.b.folder + "/" + rel) && fs::exists(t.b.folder + "/" + rel),
           (what + ": found once, everyone has it").c_str());
    expect(t.reopen() && samePath(t.state(t.a).data, t.a.folder + "/" + rel), (what + ": and after opening again").c_str());
  }
}

void testKinds() {
  Pair t("kinds");
  const std::string dir = tmpDir("k643_kinds");
  auto use = [&](const std::string& path) {
    t.a.doc.editChannel(t.ch, "sample", [&](Channel& c) { c.plugin.data = path; });
    t.sync();
    t.rest(1.0);
    return fs::path(t.state(t.a).data).parent_path().filename() == "Audio";
  };
  // Every kind a built-in plugin loads, by its name.
  for (const std::string ext : {".wav", ".wave", ".WAV", ".flac", ".mp3", ".ogg", ".wv", ".aif", ".aiff", ".aifc", ".m4a", ".aac", ".caf", ".rx2", ".rex", ".rcy", ".sf2",
                                ".sf3", ".sfz", ".png", ".jpg", ".jpeg", ".jpe", ".bmp", ".gif", ".tga", ".psd", ".hdr"}) {
    put(dir + "/kind" + ext, "content of " + ext);
    expect(use(dir + "/kind" + ext), ("kinds: " + ext + " joins the project").c_str());
  }
  // A sound file under an unusual name is known by its content.
  writeTestWav(dir + "/snare.smp", 1, 200.0f);
  expect(use(dir + "/snare.smp"), "kinds: a sound file with an unusual ending joins");
  writeTestWav(dir + "/snare", 1, 210.0f);
  expect(use(dir + "/snare"), "kinds: a sound file without an ending joins");
  // Anything else stays on this computer, where it is, and is not lost here.
  for (const std::string name : {"notes.txt", "id_rsa", "tax.pdf", "song.gridline", "keys.json"}) {
    put(dir + "/" + name, "nothing to play");
    expect(!use(dir + "/" + name) && t.state(t.a).data == dir + "/" + name && t.state(t.b).data == name, ("kinds: " + name + " does not join, and stays named here").c_str());
  }
}

}  // namespace

int main() {
  gl::test::hermeticTestEnv("k643_shared_paths");
  priv = tmpDir("k643_private");
  put(priv + "/memo.wav", kMark + "memo");
  put(priv + "/id_rsa", kMark + "key");
  put(priv + "/docs/a.wav", kMark + "folder");
  testPluginData();
  testElsewhere();
  testMaps();
  testFolder();
  testOwnFiles();
  testOlderFolder();
  testKinds();
  return finish();
}
