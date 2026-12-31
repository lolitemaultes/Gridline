// Gridline - K-321o acceptance: the Track Receipt in a collaboration of three (tests/collab/CollabSim.h:
// in-process sessions, messages delayed and reordered in memory). Alex's project uses a render of two
// licensed songs (a version 2 origin), a plainly named loop with a used match to song A (K-321i), a typed
// category and a kept version (K-321j); Calculate has filled the project's table (names, origins). Alex
// starts a session, Sam and Kim join: collab stores every file by its hash and sends no sidecars, so each
// computer reads the receipt from the project's table. Every site gives the receipt Alex had before the
// session, song by song and range by range, and keeps the same names, origins, matches and versions. A
// version kept and a fee typed on Sam's computer reach all three.
#include <sstream>
#include "../Check.h"
#include "../Hermetic.h"
#include "../collab/CollabSim.h"
#include "core/ReceiptHashes.h"
#include "core/ReceiptMatch.h"
#include "core/ReceiptOrigin.h"
#include "core/ReceiptSnapshot.h"
#include "core/Update.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::collab;

namespace {

std::string songsText(const receipt::Report& r) {
  std::ostringstream o;
  for (const receipt::SongRow& s : r.songs) {
    o << s.key << " " << receipt::secondsText(s.seconds) << " s, tier " << s.tier << ", category " << s.fields.category << ":";
    for (const receipt::Timeline& t : s.timelines) o << " part " << t.part << " " << receipt::rangesText(t.used);
    o << "\n";
  }
  return o.str();
}

const char* kSongB = "Other Artist-Second Made Up Song";
std::string nameB(const std::string& stem) { return std::string(kSongB) + "-" + stem + "--120.00bpm-Am-[Clearance Required].wav"; }

// As Calculate measures: files known by their hash (the project's table is keyed by it).
receipt::Report calculate(const Song& song, const receipt::Saved& saved) {
  static receipt::HashCache cache("");
  receipt::PassOptions o;
  o.sampleRate = prj::kRate;
  o.hashes = &cache;
  return receipt::build(receipt::measure(song, o), saved, "test");
}

receipt::SourceMap mapOf(const std::string& source, std::vector<receipt::Seg> segs) {
  receipt::SourceMap m;
  m.source = source, m.sourceName = sim::fs::path(source).filename().string(), m.sourceLength = 10.0;
  m.segs = std::move(segs);
  return m;
}

// Alex's project, as Calculate leaves it: 2 s of A (1-3 s) and 2 s of B (5-7 s, backwards) in a render,
// a loop that sounds like A's 6-8 s (a used match), song A in category B, one kept version.
Song alexProject(const std::string& dir) {
  using namespace prj;
  const std::string a = writeFile(dir, nameA("Master")), b = writeFile(dir, nameB("Keys"));
  const std::string mix = writeFile(dir, "my bounce.wav", 4.0), loop = writeFile(dir, "loop 7.wav", 2.0);
  receipt::OriginV2 o;
  o.version = 2, o.length = 4, o.v1.kind = "render";
  o.maps = {mapOf(a, {{0, 2, 1, 3}}), mapOf(b, {{2, 4, 7, 5}})};
  expect(receipt::writeOriginV2(mix, o), "setup: the render's note");
  Song s = base();
  addClip(s, audioChannel(s, mix, "bounce"), 0.0, 4.0, 0.0);
  addClip(s, audioChannel(s, loop, "loop"), 0.0, 2.0, 8.0);
  addClip(s, audioChannel(s, a, "master"), 9.0, 9.5, 12.0);  // (A itself too: the match's licensed file is in the project)
  receipt::Saved sv;
  receipt::HashCache cache("");
  receipt::Measurement m = receipt::scan(s, true, &cache);
  receipt::rememberOrigins(sv, m);
  receipt::MatchRec mr;
  mr.licensed = update::sha256File(a), mr.name = sim::fs::path(a).filename().string();
  mr.a = 6, mr.b = 8, mr.qa = 0, mr.qb = 2, mr.score = 0.93, mr.date = "2026-12-10T10:00:00";
  const std::string loopHash = update::sha256File(loop);
  expect(receipt::proposeMatch(sv, loopHash, mr), "setup: a match proposed for the loop");
  receipt::useMatch(sv, loopHash);
  sv.songs[kSongA].category = "B";
  s.trackReceipt = receipt::savedToJson(sv);
  const receipt::Report r = calculate(s, sv);
  receipt::keepSnapshot(sv, receipt::snapshotOf(r, "2026-12-11T09:00:00"));
  s.trackReceipt = receipt::savedToJson(sv);
  return s;
}

receipt::Saved savedOf(const sim::Peer& p) { return receipt::savedFromJson(p.doc.song().trackReceipt); }

bool filesArrived(const sim::Peer& p) {
  for (const Channel& c : p.doc.song().channels)
    if (c.audioClip && !sim::fs::exists(c.plugin.data)) return false;
  return true;
}

void testThreeSites(const std::string& root) {
  const std::string src = root + "/alex files";
  Song song = alexProject(src);
  const receipt::Saved alexSaved = receipt::savedFromJson(song.trackReceipt);
  const std::string want = songsText(calculate(song, alexSaved));
  std::printf("# before the session:\n%s", want.c_str());
  expect(prj::within(prj::secondsOf(calculate(song, alexSaved), prj::kSongA), 4.5, 0.05) &&
             prj::within(prj::secondsOf(calculate(song, alexSaved), kSongB), 2.0, 0.05),
         "before: song A 4.5 s (render 2 s, the matched loop 2 s, itself 0.5 s), song B 2 s");

  sim::Clock clock;
  sim::Net net(321);
  sim::Peer a, b, c;
  a.label = "Alex", b.label = "Sam", c.label = "Kim";
  for (sim::Peer* p : {&a, &b, &c}) p->id = crypto::Identity::generate();
  a.folder = sim::tmpDir("k321o_alex"), b.folder = sim::tmpDir("k321o_sam"), c.folder = sim::tmpDir("k321o_kim");
  a.doc.reset(song);
  std::string err;
  a.s = Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, ("Alex starts a session (" + err + ")").c_str());
  if (!a.s) return;
  net.add(&a);
  for (sim::Peer* p : {&b, &c}) {
    p->s = Session::join(p->doc, sim::config(p->folder, p->id, p->label, &clock), sim::ticketOf(*a.s), &err);
    a.s->admitMember(sim::memberOf(*p));
    net.add(p);
    net.connect(&a, p);
  }
  // Alex's files leave: from now on only the session's copies (by hash, without sidecars) exist.
  sim::fs::rename(src, root + "/gone");
  std::vector<sim::Peer*> all{&a, &b, &c};
  sim::settle(net, all, clock);
  for (int i = 0; i < 600 && !(filesArrived(b) && filesArrived(c)); ++i) sim::run(net, all, clock, 0.05);
  expect(filesArrived(a) && filesArrived(b) && filesArrived(c), "every file reaches Sam and Kim");
  bool noSidecar = true;
  for (sim::Peer* p : all)
    for (const auto& e : sim::fs::directory_iterator(p->folder + "/Audio"))
      if (e.path().string().find(".origin.json") != std::string::npos) noSidecar = false;
  expect(noSidecar, "(collab sends no sidecars: the receipt reads the project's table)");

  for (sim::Peer* p : all) {
    const std::string got = songsText(calculate(p->doc.song(), savedOf(*p)));
    if (got != want) std::printf("# %s:\n%s", p->label.c_str(), got.c_str());
    expect(got == want, (p->label + ": the receipt Alex had before the session (songs, seconds, tiers, categories, ranges)").c_str());
  }
  const receipt::Saved sa = savedOf(a);
  bool same = true;
  for (sim::Peer* p : {&b, &c}) {
    const receipt::Saved sp = savedOf(*p);
    same = same && sp.names == sa.names && sp.origins == sa.origins && sp.matches == sa.matches && sp.snapshots == sa.snapshots;
  }
  expect(same && !sa.names.empty() && !sa.origins.empty() && sa.matches.size() == 1 && sa.snapshots.size() == 1,
         "every site keeps the same names, origins, matches and kept version");

  // Sam keeps a version and types a fee; it reaches Alex and Kim.
  {
    receipt::Saved sv = savedOf(b);
    sv.songs[prj::kSongA].fee = "250";
    receipt::keepSnapshot(sv, receipt::snapshotOf(calculate(b.doc.song(), sv), "2026-12-18T12:00:00"));
    const std::string text = receipt::savedToJson(sv);
    b.doc.editSong("Track Receipt", [&](Song& s) { s.trackReceipt = text; });
  }
  sim::settle(net, all, clock);
  bool reached = true;
  for (sim::Peer* p : {&a, &c}) {
    const receipt::Saved sp = savedOf(*p);
    reached = reached && sp.snapshots.size() == 2 && receipt::keptSnapshots(sp).size() == 2 && sp.songs.count(prj::kSongA) && sp.songs.at(prj::kSongA).fee == "250";
  }
  expect(reached && savedOf(a) == savedOf(b) && savedOf(c) == savedOf(b), "a version kept and a fee typed by Sam reach Alex and Kim");
  a.s.reset(), b.s.reset(), c.s.reset();
}

// What Alex typed for files (keyed by path in a project of one's own), and what Sam then types in the
// session: nobody receives a folder of another computer, and the typed fields follow their files.
void testNoFolders(const std::string& root) {
  const std::string src = root + "/alex private";
  const std::string loop = prj::writeFile(src, "loop.wav", 4.0), beat = prj::writeFile(src, "beat.wav", 3.0);
  Song song = prj::base();
  prj::addClip(song, prj::audioChannel(song, loop, "loop"), 0.0, 2.0, 0.0);
  prj::addClip(song, prj::audioChannel(song, beat, "beat"), 0.0, 3.0, 6.0);
  receipt::Saved sv;
  sv.files[loop].ticked = 1, sv.files[loop].song = receipt::ownSongKey(loop), sv.files[loop].ranges = "0:00-0:01";
  sv.songs[receipt::ownSongKey(loop)].fee = "250";
  sv.files[src + "/deleted.wav"].ticked = 1;  // (a file that has left the project)
  song.trackReceipt = receipt::savedToJson(sv);

  sim::Clock clock;
  sim::Net net(322);
  sim::Peer a, b;
  a.label = "Alex", b.label = "Sam";
  for (sim::Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
  a.folder = sim::tmpDir("k321o_nf_alex"), b.folder = sim::tmpDir("k321o_nf_sam");
  a.doc.reset(song);
  std::string err;
  a.s = Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, "no folders: the session starts");
  if (!a.s) return;
  net.add(&a);
  b.s = Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  std::vector<sim::Peer*> all{&a, &b};
  sim::settle(net, all, clock);
  for (int i = 0; i < 600 && !filesArrived(b); ++i) sim::run(net, all, clock, 0.05);

  const std::string got = b.doc.song().trackReceipt;
  if (got.find(src) != std::string::npos) std::printf("# Sam receives: %s\n", got.c_str());
  expect(!got.empty() && got.find(src) == std::string::npos, "no folders: Sam receives the typed fields without Alex's folder");
  const auto loopOf = [](const receipt::Report& r) {
    for (const receipt::SongRow& s : r.songs)
      if (s.key.rfind(receipt::kOwnSong, 0) == 0) return receipt::secondsText(s.seconds) + " s fee " + s.fields.fee;
    return std::string("(no such song)");
  };
  for (sim::Peer* p : all) {
    const std::string l = loopOf(calculate(p->doc.song(), savedOf(*p)));
    expect(l == "2.0 s fee 250", ("no folders: " + p->label + " has the loop on its own, measured, with its typed fee (" + l + ")").c_str());
  }
  // Sam ticks the other file and keeps it apart, as the files page does.
  {
    receipt::Saved mine = savedOf(b);
    std::string beatHere, loopHere;
    for (const Channel& c : b.doc.song().channels)
      if (c.audioClip) (c.name == "beat" ? beatHere : loopHere) = c.plugin.data;
    receipt::fileFieldsFor(mine, beatHere).ticked = 1;
    receipt::fileFieldsFor(mine, beatHere).song = receipt::ownSongKey(beatHere);
    receipt::fileFieldsFor(mine, loopHere).seconds = "";  // (opened only: what was typed stays)
    expect(receipt::fileFieldsFor(mine, loopHere).ranges == "0:00-0:01", "no folders: editing a file starts from what was typed for it");
    const std::string text = receipt::savedToJson(mine);
    b.doc.editSong("Track Receipt", [&](Song& s) { s.trackReceipt = text; });
  }
  sim::settle(net, all, clock);
  const std::string back = a.doc.song().trackReceipt;
  const std::string samFolder = sim::fs::absolute(b.folder).lexically_normal().string();
  expect(back == b.doc.song().trackReceipt && back.find(samFolder) == std::string::npos && back.find("/Audio/") == std::string::npos,
         "no folders: what Sam types reaches Alex without Sam's folder");
  expect(calculate(a.doc.song(), savedOf(a)).songs.size() == 2, "no folders: Alex sees both files as songs");
  a.s.reset(), b.s.reset();
}

}  // namespace

int main() {
  const std::string root = sim::fs::path(gl::test::hermeticTestEnv("k321o_collab")).lexically_normal().string();
  sim::fs::current_path(root);  // (sim::tmpDir writes under the working folder)
  testThreeSites(root);
  testNoFolders(root);
  return finish();
}
