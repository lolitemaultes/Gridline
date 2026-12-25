// Gridline - K-566: what an FL Studio import keeps for the exporter (Song::flOrigin) names places on the computer
// that imported it: sample paths, the data folder, plugin files. It stays on that computer. Alex imports a project
// (made here with the exporter: a sampler with a sample, a missing sample, a plugin of another company with its
// file's path) and shares it; everything Alex's session sends is recorded and searched for the folder, also as FL's
// 16-bit text inside base64. Alex's own FL export stays byte for byte what it was, through Sam's edits, undo, a
// lost connection, a restored checkpoint, closing, opening and leaving. Sam's export is written from the song.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include "../Check.h"
#include "../Hermetic.h"
#include "../collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/HistoryTimeline.h"
#include "core/Project.h"
#include "core/flp/Flp.h"
#include "core/flp/FlpExport.h"
#include "core/flp/FlpOrigin.h"
#include "core/flp/FlpWriter.h"
#include "host/Backend.h"
#include "track_receipt_projects.h"

using namespace gl;
using namespace gl::collab;

namespace {

std::string utf16(const std::string& s) {
  std::string o;
  for (char c : s) o += c, o += '\0';
  return o;
}

// How `text` can look inside base64 (at each of the three places it can start), without the ends that depend on
// what is around it.
std::vector<std::string> inBase64(const std::string& text) {
  std::vector<std::string> out;
  for (size_t lead = 0; lead < 3; ++lead) {
    const size_t whole = (lead + text.size()) / 3 * 3;
    std::string b = host::base64Encode(std::string(lead, 'x') + text.substr(0, whole - lead));
    out.push_back(b.substr(lead ? 4 : 0));
  }
  return out;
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
  bool has(const std::string& t) const {
    std::string plain = sent;
    for (char& c : plain) c = c == '-' ? '+' : c == '_' ? '/' : c;
    if (sent.find(t) != std::string::npos) return true;
    for (const std::string& form : {t, utf16(t)})
      for (const std::string& b : inBase64(form))
        if (plain.find(b) != std::string::npos) return true;
    return false;
  }
  void clean(const std::string& when, const std::string& folder) {
    expect(!sent.empty() && !has(folder), (when + ": nothing sent names a folder of the importer's computer").c_str());
    sent.clear();
  }
};

flp::Bytes flExport(const Song& s, const std::string& dir, flp::ExportReport* rep = nullptr) {
  flp::ExportOptions o;
  o.projectDir = dir;
  o.renderInstruments = false;
  flp::Bytes out;
  flp::ExportReport r;
  Song c = s;
  c.info.workTime = 0;  // (the time worked on it goes on)
  if (!flp::exportFlp(c, out, r, o)) out.clear();
  if (rep) *rep = r;
  return out;
}

// An FL project in `dir`, written with Gridline's exporter; false when it cannot be.
bool writeFlProject(const std::string& dir, const std::string& file) {
  Song s = makeEmptySong();
  const auto channel = [&](const std::string& name, const std::string& type, const std::string& data) {
    Channel c;
    c.id = s.allocateId(), c.name = name, c.plugin = defaultPluginState(type), c.plugin.type = type, c.plugin.data = data;
    s.channels.push_back(c);
    return c.id;
  };
  channel("Kick", "gl.sampler", prj::writeFile(dir + "/drums", "kick.wav", 1.0));
  channel("Gone", "gl.sampler", dir + "/lost/gone.wav");
  channel("Other company", "vst2:1A2B3C4D", "vst2c1:" + host::base64Encode("a state"));
  Song once;
  flp::Report r;
  std::string err;
  if (!importFlpBytes(flExport(s, dir), once, r, &err, "", dir)) return false;
  // What FL itself writes and Gridline does not model: the data folder, and the plugin's file in its wrapper.
  bool folder = false, plugin = false;
  const FlBlobs::Map blobs = once.flOrigin.blobs.map();  // (a copy: the loop writes the song's own)
  for (const auto& [key, blob] : blobs) {
    if (key != "proj" && key.rfind("plug/", 0) != 0) continue;
    flp::EventList ev = flp::decodeEvents(blob);
    bool wrapped = false;
    for (flp::RawEvent& e : ev) {
      if (key == "proj" && e.id == 202) e.data = flp::utf16z(dir + "/project data"), folder = true;
      if (e.id == 201) wrapped = e.view().text() == "Fruity Wrapper";
    }
    for (flp::RawEvent& e : ev)
      if (e.id == 213 && wrapped) {
        const std::string path = dir + "/plugins/Other.dll";
        flp::ByteWriter x;
        x.u32(55), x.u64(path.size()), x.bytes(path.data(), path.size());
        e.data.insert(e.data.end(), x.b.begin(), x.b.end());
        plugin = true;
      }
    once.flOrigin.blobs[key] = flp::eventsBlob(ev);
  }
  const flp::Bytes bytes = flExport(once, dir);
  std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return folder && plugin && !bytes.empty();
}

void testAll(const std::string& root) {
  const std::string alex = root + "/alexprivate", sam = root + "/samprivate", secret = "alexprivate";
  std::string err;
  sim::Clock clock;
  sim::Net net(566);
  net.maxDelay = 0.01;
  sim::Peer a, b;
  a.label = "Alex", b.label = "Sam";
  for (sim::Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
  a.folder = sim::fs::absolute(alex + "/session").string(), b.folder = sim::fs::absolute(sam + "/session").string();
  sim::fs::create_directories(a.folder), sim::fs::create_directories(b.folder);

  expect(writeFlProject(alex, alex + "/song.flp"), "(an FL project with a data folder and a plugin's file)");
  Song imported;
  flp::Report report;
  expect(importFlp(alex + "/song.flp", imported, report, &err) && !imported.flOrigin.empty(), ("Alex imports it (" + err + ")").c_str());
  const FlOrigin origin = imported.flOrigin;
  {
    Recorder probe;
    for (const auto& [k, v] : origin.blobs) probe.sent += host::base64Encode(v) + "\n";
    expect(probe.has(secret) && probe.has("Other.dll") && probe.has("project data"), "(the search finds a folder, a plugin's file and the data folder in it)");
  }
  a.doc.reset(imported);
  history::saveCheckpoint(a.doc, "As imported", "2026-12-01T10:00:00Z");
  const std::string checkpoint = a.doc.song().historyCheckpoints.at(0).id;

  a.s = Session::create(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  expect(a.s != nullptr, ("Alex shares it (" + err + ")").c_str());
  if (!a.s) return;
  Recorder ra;
  net.add(&a);
  ra.on(*a.s);
  b.s = Session::join(b.doc, sim::config(b.folder, b.id, b.label, &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(b));
  net.add(&b);
  net.connect(&a, &b);
  const std::vector<sim::Peer*> all{&a, &b};
  const auto settle = [&] {
    sim::settle(net, all, clock);
    sim::run(net, all, clock, 1.5);
  };
  settle();
  const flp::Bytes exact = flExport(a.doc.song(), alex);
  const auto alexKeeps = [&](const std::string& when) {
    expect(a.doc.song().flOrigin == origin, (when + ": Alex still has all of what the import kept").c_str());
    expect(!exact.empty() && flExport(a.doc.song(), alex) == exact, (when + ": Alex's FL export is byte for byte what it was").c_str());
  };
  const auto samHasNone = [&](const std::string& when) {
    expect(b.doc.song().flOrigin.empty() && b.doc.song().flOrigin.elsewhere, (when + ": Sam's project knows that somebody else holds it").c_str());
  };

  // ---- shared
  expect(ra.has("Other company"), "(the recording holds what is sent: a channel's name)");
  ra.clean("shared", secret);
  alexKeeps("shared");
  samHasNone("shared");
  expect(sharedSongDigest(a.doc.song()) == sharedSongDigest(b.doc.song()), "shared: both hold the same shared song");

  // ---- Sam's own FL export
  {
    flp::ExportReport rep;
    const flp::Bytes out = flExport(b.doc.song(), sam, &rep);
    Song back;
    flp::Report r;
    expect(!out.empty() && importFlpBytes(out, back, r, &err, "", sam), ("Sam's FL export opens again (" + err + ")").c_str());
    std::vector<std::string> names;
    for (const Channel& c : back.channels) names.push_back(c.name);
    expect(names == std::vector<std::string>{"Kick", "Gone", "Other company"} && back.channels[2].plugin.type == "vst2:1A2B3C4D" &&
               back.channels[2].plugin.data == b.doc.song().channels[2].plugin.data,
           "Sam's FL export has the channels, and the other company's plugin with its state");
    expect(!rep.counts.count("channels (verbatim)"), "Sam's FL export is written from the song's values");
    bool talks = false;
    for (const std::string& w : rep.warnings) talks = talks || w.find("import") != std::string::npos;
    expect(!talks, "Sam's FL export gives no warning about an import Sam never made");
  }

  // ---- edits, undo, a lost connection
  const ObjectId kick = a.doc.song().channels[0].id;
  b.doc.editChannel(kick, "gain", [](Channel& c) { c.gain = 0.31f; });
  settle();
  expect(a.doc.song().channel(kick)->gain == 0.31f && a.doc.song().flOrigin == origin, "Sam's edit reaches Alex, who keeps what the import kept");
  b.doc.undo();
  settle();
  alexKeeps("Sam's edit undone");
  a.doc.editChannel(kick, "pan", [](Channel& c) { c.pan = 0.5f; });
  net.disconnect(&a, &b);
  b.doc.editChannel(kick, "gain", [](Channel& c) { c.gain = 0.42f; });
  settle();
  net.connect(&a, &b);
  settle();
  b.doc.undo();
  settle();
  a.doc.undo();
  settle();
  ra.clean("edits, undo and a reconnect", secret);
  alexKeeps("edits, undo and a reconnect");
  samHasNone("edits, undo and a reconnect");

  // ---- a checkpoint made and restored, by either; a song that comes without it
  history::saveCheckpoint(a.doc, "Later", "2026-12-20T11:00:00Z");
  settle();
  for (sim::Peer* p : all) {
    expect(history::restoreCheckpoint(p->doc, checkpoint, &err), (p->label + " restores the checkpoint made after the import").c_str());
    settle();
    alexKeeps("the checkpoint restored by " + p->label);
    samHasNone("the checkpoint restored by " + p->label);
  }
  Song without = a.doc.song();
  without.flOrigin = FlOrigin();
  a.doc.editSong("Version", [&](Song& s) { s = without; });
  settle();
  alexKeeps("a version without it");
  a.doc.undo();
  settle();
  alexKeeps("undone again");
  ra.clean("checkpoints and a version", secret);

  // ---- closed and opened again, both
  net.disconnect(&a, &b);
  a.s->saveNow(), b.s->saveNow();
  a.s.reset(), b.s.reset();
  a.doc.reset(makeEmptySong()), b.doc.reset(makeEmptySong());
  a.s = Session::open(a.doc, sim::config(a.folder, a.id, a.label, &clock), &err);
  b.s = Session::open(b.doc, sim::config(b.folder, b.id, b.label, &clock), &err);
  expect(a.s && b.s, ("both open the session again (" + err + ")").c_str());
  if (!a.s || !b.s) return;
  net.add(&a), net.add(&b);
  ra.on(*a.s);
  net.connect(&a, &b);
  settle();
  a.doc.editChannel(kick, "gain", [](Channel& c) { c.gain = 0.11f; });
  settle();
  a.doc.undo();
  settle();
  ra.clean("opened again", secret);
  alexKeeps("opened again");
  samHasNone("opened again");

  // ---- both leave and keep their copy
  a.s->leave(false), b.s->leave(false);
  a.s.reset(), b.s.reset();
  expect(a.doc.song().flOrigin == origin, "left: Alex's project still has it");
  for (sim::Peer* p : all) {
    const std::string file = p->folder + "/left.gridline";
    Song back;
    expect(saveProject(file, p->doc.song(), &err) && loadProject(file, back, &err) && back.flOrigin == p->doc.song().flOrigin,
           ("left: " + p->label + "'s saved project opens with the same").c_str());
  }
  expect(b.doc.song().flOrigin.elsewhere, "left: Sam's project still knows that somebody else holds it");
}

// A session started before K-566 (tests/fixtures/k566_old_session: made by the code of that time from the project
// above; its identity was made for it) holds the import data in the shared project, and still does: everybody in it
// keeps it and somebody invited later gets it, as the changelog and the help say.
void testOldSession(const std::string& root, const std::string& fixture) {
  std::string err, text;
  sim::fs::copy(fixture, root + "/old", sim::fs::copy_options::recursive);
  {
    std::ifstream in(root + "/old/identity.json", std::ios::binary);
    text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  sim::Clock clock;
  sim::Net net(567);
  sim::Peer a, c;
  Json id;
  expect(jsonParse(text, id) && crypto::Identity::fromJson(id, a.id), "(the old session's identity reads)");
  c.id = crypto::Identity::generate();
  a.folder = root + "/old/session", c.folder = root + "/later";
  sim::fs::create_directories(c.folder);
  a.s = Session::open(a.doc, sim::config(a.folder, a.id, "Alex", &clock), &err);
  expect(a.s != nullptr, ("an old session opens (" + err + ")").c_str());
  if (!a.s) return;
  const FlOrigin held = a.doc.song().flOrigin;
  expect(!held.empty(), "an old session: its member still has what the import kept");
  net.add(&a);
  c.s = Session::join(c.doc, sim::config(c.folder, c.id, "Kim", &clock), sim::ticketOf(*a.s), &err);
  a.s->admitMember(sim::memberOf(c));
  net.add(&c);
  net.connect(&a, &c);
  const std::vector<sim::Peer*> all{&a, &c};
  sim::settle(net, all, clock);
  expect(c.doc.song().channels.size() == 3 && c.doc.song().flOrigin == held, "an old session: somebody invited later gets it too");
  a.doc.editChannel(a.doc.song().channels[0].id, "gain", [](Channel& x) { x.gain = 0.2f; });
  sim::settle(net, all, clock);
  a.doc.undo();
  sim::settle(net, all, clock);
  expect(a.doc.song().flOrigin == held && c.doc.song().flOrigin == held, "an old session: edits leave it with both");
}

}  // namespace

int main() {
  const std::string fixture = sim::fs::absolute("tests/fixtures/k566_old_session").string();
  const std::string root = sim::fs::path(gl::test::hermeticTestEnv("k566_flp")).lexically_normal().string();
  sim::fs::current_path(root);
  testAll(root);
  testOldSession(root, fixture);
  return finish();
}
