// Gridline - K-566: a collab session never tells the others where files are on this computer. Everything Alex's
// and Sam's sessions send (every message on every stream) is recorded and searched for the folders of the
// sender's computer: at the start (samples, a missing sample, a missing cabinet folder, a missing file of a
// Windows computer, a named checkpoint made before, typed Track Receipt fields, a kept version), while files are
// added, an assistant writes receipt fields by path, checkpoints are made and restored, steps are undone, the
// partner adds a file, and after the session is opened again. A missing file goes out as its bare name, while its
// own computer keeps the place: once the file is back, the next opening shares it.
// (What an installed third-party plugin keeps in its own saved state is that plugin's data and is not searched.)
#include <algorithm>
#include <cstdio>
#include <fstream>
#include "../Check.h"
#include "../Hermetic.h"
#include "../collab/CollabSim.h"
#include "collab/Lifecycle.h"
#include "collab/LocalState.h"
#include "core/HistoryTimeline.h"
#include "core/ProjectInterop.h"
#include "core/ReceiptSnapshot.h"
#include "core/TrackReceipt.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::collab;

namespace {

// Text as a plugin's region model or a base64 blob would hide it is not text: the hex spelling is searched too.
std::string hexOf(const std::string& s) {
  static const char* d = "0123456789abcdef";
  std::string o;
  for (char c : s) o += d[static_cast<unsigned char>(c) >> 4], o += d[static_cast<unsigned char>(c) & 15];
  return o;
}

struct Recorder {
  std::string sent;
  void on(Session& s) {
    auto to = s.sendFn;
    s.sendFn = [this, to](SiteId site, int stream, const std::string& w) {
      sent += w, sent += '\n';
      to(site, stream, w);
    };
  }
  bool has(const std::string& t) const { return sent.find(t) != std::string::npos || sent.find(hexOf(t)) != std::string::npos; }
  // Nothing of `folders` in what was sent since the last call; prints the first place.
  void clean(const std::string& when, const std::vector<std::string>& folders) {
    std::string found;
    for (const std::string& f : folders)
      if (has(f)) {
        found = f;
        const size_t at = sent.find(f);
        std::printf("# %s: sent \"%s\": ...%s...\n", when.c_str(), f.c_str(),
                    at == std::string::npos ? "(as hex)" : sent.substr(at > 90 ? at - 90 : 0, 260).c_str());
      }
    expect(!sent.empty() && found.empty(), (when + ": nothing sent names a folder of the sender's computer").c_str());
    sent.clear();
  }
};

bool arrived(const sim::Peer& p) {
  bool ok = true;
  Song s = p.doc.song();
  forEachRef(s, [&](std::string& f, bool) {
    if (f.find("Audio") != std::string::npos && !sim::fs::exists(f)) ok = false;
  });
  return ok;
}

std::string dataOf(const sim::Peer& p, ObjectId ch) {
  const Channel* c = p.doc.song().channel(ch);
  return c ? c->plugin.data : std::string("(no channel)");
}

std::string cabOf(const sim::Peer& p) {
  for (const MixerTrack& m : p.doc.song().mixer)
    for (const auto& sl : m.slots)
      if (sl.plugin.type == "gl.amprack") return sl.plugin.data;
  return "(no cabinet)";
}

void testAll(const std::string& root) {
  const std::string alex = root + "/alexprivate", sam = root + "/samprivate";
  const std::string kick = prj::writeFile(alex + "/drums", "kick.wav", 1.0), gone = alex + "/lost/gone.wav", gone2 = alex + "/other/gone.wav";
  const std::string win = "C:\\Homes\\alexprivate\\Music\\hat.wav", cab = alex + "/cabinets";
  std::vector<std::string> alexFolders = {"alexprivate"}, samFolders = {"samprivate"};

  sim::Clock clock;
  sim::Net net(566);
  net.maxDelay = 0.01;
  sim::Peer a, b;
  a.label = "Alex", b.label = "Sam";
  for (sim::Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
  a.folder = sim::fs::absolute(alex + "/session").string(), b.folder = sim::fs::absolute(sam + "/session").string();
  sim::fs::create_directories(a.folder), sim::fs::create_directories(b.folder);

  a.doc.reset(makeEmptySong());
  const auto sampler = [](sim::Peer& p, const std::string& name, const std::string& file) {
    const ObjectId ch = p.doc.addChannel(name, "gl.sampler");
    p.doc.editChannel(ch, "sample", [&](Channel& c) { c.plugin.data = file; });
    return ch;
  };
  const ObjectId chKick = sampler(a, "Kick channel", kick), chGone = sampler(a, "Gone", gone), chGone2 = sampler(a, "Gone too", gone2);
  const ObjectId chWin = sampler(a, "Hat", win);
  a.doc.editMixerTrack(a.doc.song().mixer[1].id, "cabinet", [&](MixerTrack& m) {
    m.slots[0].plugin.type = "gl.amprack";
    m.slots[0].plugin.data = "cabdir=" + cab + "\n";
    normalizePluginState(m.slots[0].plugin);
  });
  receipt::Saved sv;
  for (const std::string& f : {kick, gone, win}) sv.files[f].ticked = 1, sv.files[f].song = receipt::ownSongKey(f);
  sv.songs[receipt::ownSongKey(kick)].fee = "100";
  const auto receiptOf = [](const receipt::Saved& s) { return receipt::savedToJson(s); };
  a.doc.editSong("Track Receipt", [&](Song& s) { s.trackReceipt = receiptOf(sv); });
  history::saveCheckpoint(a.doc, "Before we share", "2026-12-01T10:00:00Z");
  const std::string checkpoint = a.doc.song().historyCheckpoints.at(0).id;

  std::string err;
  a.s = Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, ("Alex starts a session (" + err + ")").c_str());
  if (!a.s) return;
  Recorder ra, rb;
  net.add(&a);
  ra.on(*a.s);
  b.s = Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  rb.on(*b.s);
  net.connect(&a, &b);
  const std::vector<sim::Peer*> all{&a, &b};
  const auto settle = [&] {
    sim::settle(net, all, clock);
    for (int i = 0; i < 600 && !(arrived(a) && arrived(b)); ++i) sim::run(net, all, clock, 0.05);
  };
  settle();

  // ---- the start
  expect(ra.has("Kick channel") && ra.has("Before we share"), "(the recording holds what is sent: a channel's and a checkpoint's name)");
  ra.clean("start", alexFolders);
  expect(sim::fs::exists(dataOf(b, chKick)), "start: Sam has the kick");
  expect(dataOf(b, chGone) == "gone.wav" && dataOf(b, chGone2) == "gone (2).wav" && dataOf(b, chWin) == "hat.wav",
         ("start: Sam sees the missing files by their names (" + dataOf(b, chGone) + ", " + dataOf(b, chGone2) + ", " + dataOf(b, chWin) + ")").c_str());
  expect(cabOf(b).rfind("cabdir=cabinets\n", 0) == 0, "start: Sam sees the missing cabinet folder by its name");
  const auto alexKeeps = [&](const std::string& when) {
    expect(dataOf(a, chGone) == gone && dataOf(a, chGone2) == gone2 && dataOf(a, chWin) == win && cabOf(a) == "cabdir=" + cab + "\n",
           (when + ": Alex's project still says where the missing files were").c_str());
  };
  alexKeeps("start");
  expect(sharedSongDigest(a.doc.song()) == sharedSongDigest(b.doc.song()), "start: both hold the same shared song");

  // ---- the partner edits the channels of the missing files
  for (ObjectId ch : {chGone, chGone2, chWin}) b.doc.editChannel(ch, "route", [](Channel& c) { c.mixerTrack = 3; });
  settle();
  expect(a.doc.song().channel(chGone)->mixerTrack == 3, "partner's edit: it reaches Alex");
  alexKeeps("partner's edit");
  rb.clean("partner's edit", samFolders);

  // ---- files added in the session, by both
  const ObjectId chSnare = sampler(a, "Snare", prj::writeFile(alex + "/drums", "snare.wav", 1.2));
  const ObjectId chLost = sampler(a, "Lost", alex + "/lost/later.wav");
  Song take = a.doc.song();
  const ObjectId chTake = prj::audioChannel(take, prj::writeFile(alex + "/recordings", "take 1.wav", 1.4), "Take");
  prj::addClip(take, chTake, 0.0, 1.0, 0.0);
  a.doc.editSong("Record", [&](Song& s) { s = take; });
  const ObjectId chSamGone = sampler(b, "Sam's gone", sam + "/lost/gone.wav");  // the name of Alex's missing file
  const ObjectId chSam = sampler(b, "Sam's", prj::writeFile(sam + "/loops", "sam.wav", 1.6));
  settle();
  expect(sim::fs::exists(dataOf(b, chSnare)) && sim::fs::exists(dataOf(b, chTake)) && sim::fs::exists(dataOf(a, chSam)) && dataOf(b, chLost) == "later.wav",
         "files added: they reach the other, a missing one by its name");
  expect(dataOf(a, chSamGone) == "gone (3).wav" && dataOf(b, chSamGone) == sam + "/lost/gone.wav" && dataOf(b, chGone) == "gone.wav",
         ("files added: a missing file of Sam's with the same name stays apart from Alex's (" + dataOf(a, chSamGone) + ")").c_str());
  alexKeeps("files added");
  ra.clean("files added", alexFolders);
  rb.clean("files added", samFolders);

  // ---- receipt fields by path, as an assistant may write them, and a version with a path in it
  {
    receipt::Saved x = receipt::savedFromJson(a.doc.song().trackReceipt);
    x.files[a.folder + "/Audio/" + sim::fs::path(dataOf(a, chSnare)).filename().string()].ticked = 1;
    x.files[alex + "/drums/snare.wav"].seconds = "0.5";
    x.files[alex + "/elsewhere/never here.wav"].ticked = 1;
    x.merges["Some song"] = "file:" + alex + "/elsewhere/never here.wav";
    receipt::Snapshot v;
    v.date = "2026-12-20T10:00:00", v.id = "0123456789abcdef";
    v.songs.push_back({});
    v.songs[0].key = "file:" + alex + "/elsewhere/v.wav", v.songs[0].title = "v";
    x.snapshots.push_back(receipt::toJson(v));
    a.doc.editSong("Track Receipt", [&](Song& s) { s.trackReceipt = receiptOf(x); });
    settle();
    const receipt::Saved got = receipt::savedFromJson(b.doc.song().trackReceipt);
    const std::string byHash = "sha256:" + sim::fs::path(dataOf(a, chSnare)).stem().string();
    expect(got.files.count(byHash) && got.files.at(byHash).ticked == 1 && got.files.at(byHash).seconds == "0.5" && got.files.count("never here.wav"),
           "receipt by path: Sam gets the fields by the file's hash, or its name");
    expect(a.doc.song().trackReceipt == b.doc.song().trackReceipt, "receipt by path: both hold the same");
    ra.clean("receipt by path", alexFolders);
    a.doc.undo();
    settle();
    a.doc.redo();
    settle();
    expect(a.doc.song().trackReceipt == b.doc.song().trackReceipt, "receipt, undo and redo: both hold the same");
    ra.clean("receipt, undo and redo", alexFolders);
  }

  // ---- checkpoints: made in the session, and restored
  history::saveCheckpoint(a.doc, "In the session", "2026-12-20T11:00:00Z");
  settle();
  ra.clean("a checkpoint", alexFolders);
  expect(sharedSongDigest(a.doc.song()) == sharedSongDigest(b.doc.song()), "a checkpoint: both hold the same shared song");
  expect(history::restoreCheckpoint(b.doc, checkpoint, &err), "Sam restores the checkpoint made before the session");
  settle();
  expect(b.doc.song().channel(chSnare) == nullptr && sim::fs::exists(dataOf(b, chKick)) && sim::fs::exists(dataOf(a, chKick)),
         ("restored: the kick is found on both computers (" + dataOf(b, chKick) + ")").c_str());
  alexKeeps("restored by Sam");
  rb.clean("restore", samFolders);
  b.doc.undo();
  settle();
  expect(b.doc.song().channel(chSnare) != nullptr && sim::fs::exists(dataOf(a, chSnare)), "the restore undone: the snare is back");
  rb.clean("restore undone", samFolders);
  sampler(a, "After", prj::writeFile(alex + "/drums", "after.wav", 0.9));
  settle();
  ra.clean("Alex goes on after the restore", alexFolders);

  // ---- a saved copy is Alex's own; saving it sends nothing about folders
  std::string file;
  expect(exportPlainProject(a.doc.song(), a.folder, alex + "/copy", "Copy", false, &file, &err), ("a saved copy is written (" + err + ")").c_str());
  Song copy;
  expect(loadProject(file, copy, &err) && copy.channel(chGone) && copy.channel(chGone)->plugin.data == gone, "a saved copy: Alex's missing file keeps its place");
  {  // the copy, away from the session: its checkpoint still plays
    Document alone;
    alone.reset(copy);
    std::string e2;
    expect(history::restoreCheckpoint(alone, a.doc.song().historyCheckpoints.back().id, &e2, alex + "/copy") && alone.song().channel(chSnare) &&
               sim::fs::exists(alone.song().channel(chSnare)->plugin.data) &&
               sim::samePath(sim::fs::path(alone.song().channel(chSnare)->plugin.data).parent_path().string(), alex + "/copy/Audio"),
           "a saved copy: a checkpoint made in the session finds its files beside the copy");
  }
  a.doc.editChannel(chKick, "route", [](Channel& c) { c.mixerTrack = 5; });
  settle();
  ra.clean("a saved copy", alexFolders);

  // ---- closed; the missing file is found; opened again
  net.disconnect(&a, &b);
  a.s.reset();
  prj::writeFile(alex + "/lost", "gone.wav", 1.8);
  a.s = Session::open(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, ("Alex opens the session again (" + err + ")").c_str());
  if (!a.s) return;
  net.add(&a);
  ra.on(*a.s);
  expect(dataOf(a, chGone2) == gone2 && dataOf(a, chWin) == win, "opened again: Alex's project still says where the missing files were");
  net.connect(&a, &b);
  settle();
  expect(sim::fs::exists(dataOf(a, chGone)) && dataOf(b, chGone).find("Audio") != std::string::npos && sim::fs::exists(dataOf(b, chGone)),
         ("opened again: the file that is back reaches Sam (" + dataOf(b, chGone) + ")").c_str());
  ra.clean("opened again", alexFolders);
  a.s.reset(), b.s.reset();
}

}  // namespace

int main() {
  const std::string root = sim::fs::path(gl::test::hermeticTestEnv("k566_paths")).lexically_normal().string();
  sim::fs::current_path(root);
  testAll(root);
  return finish();
}
