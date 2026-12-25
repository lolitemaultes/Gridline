// Gridline - K-483: the way back of a proposal. At the Propose level an assistant's change is measured on the song and taken back
// inside its own open step, so nothing of it is left: the song field by field, the undo and redo lists, the "changed" mark, what is
// selected, the pattern shown and the song that plays, and in a shared project nothing goes to the others. Accepted, it is one named
// step on what the user and the others did meanwhile, or it is refused in plain words when its numbers mean something else now.
#include <functional>
#include <string>
#include <vector>
#include "../Check.h"
#include "../Hermetic.h"
#include "../collab/CollabSim.h"
#include "core/Arrangements.h"
#include "core/Document.h"
#include "core/Mcp.h"
#include "core/PluginInfo.h"
#include "core/ProjectScript.h"

using namespace gl;
using namespace gl::mcp;

namespace {

struct Assistant {
  Document& doc;
  script::SimpleProjectHost host{doc};
  Environment env{doc, host};
  Session session{env};
  int id = 1;
  double t = 1000;
  explicit Assistant(Document& d) : doc(d) {
    env.now = [this] { return t += 0.5; };
    session.handle(R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-06-18","clientInfo":{"name":"helper"}}})");
    env.propose = true;
  }
  Json call(const std::string& tool, std::string args) {
    for (char& c : args)
      if (c == '\'') c = '"';
    Json out;
    parse(session.handle("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id++) + ",\"method\":\"tools/call\",\"params\":{\"name\":\"" + tool + "\",\"arguments\":" + args + "}}"), out);
    const Json* r = out.find("result");
    return r ? *r : out;
  }
  bool fails(const std::string& tool, const std::string& args) {
    const Json r = call(tool, args);
    const Json* e = r.find("isError");
    return e && e->boolean;
  }
  bool accept(std::string* why = nullptr) {
    std::string err;
    const bool done = !env.proposals.empty() && acceptProposal(env, env.proposals.front().id, err);
    if (why) *why = err;
    return done;
  }
};

// Everything the user has: the song, both lists of steps by name, the mark, the selection, the pattern shown, the transport.
struct State {
  Song song;
  std::vector<std::string> steps;
  size_t at = 0;
  bool modified = false, playing = false, songMode = false;
  Tick pos = 0;
  std::pair<Tick, Tick> time;
  std::vector<ObjectId> channels, clips;
  ObjectId pattern = kNoId, mixer = kNoId;
  bool operator==(const State& o) const {
    return song == o.song && song.nextId == o.song.nextId && steps == o.steps && at == o.at && modified == o.modified && playing == o.playing && songMode == o.songMode && pos == o.pos &&
           time == o.time && channels == o.channels && clips == o.clips && pattern == o.pattern && mixer == o.mixer;
  }
};
State stateOf(const Assistant& a) {
  State s;
  s.song = a.doc.song();
  s.steps = a.doc.history().labels();
  s.at = a.doc.history().position();
  s.modified = a.doc.modified();
  s.playing = a.host.playing(), s.songMode = a.host.songMode(), s.pos = a.host.position(), s.time = a.host.timeSelection();
  s.channels = a.host.selectedChannels(), s.clips = a.host.selectedClips(), s.pattern = a.host.currentPattern(), s.mixer = a.host.selectedMixer();
  return s;
}

void fill(Document& d) {
  Song s = makeEmptySong();
  s.tempo = 120;
  d.reset(s);
  for (const char* n : {"Kick", "Clap", "Bass"}) d.addChannel(n, "gl.synth");
  d.clonePattern(d.song().patterns[0].id);
  d.addClip(d.song().patterns[0].id, 0, 0);
}

// Changes of every sort: a value, a new object, a removed one, plugins, notes, a script that also selects.
const std::pair<const char*, const char*> kCalls[] = {
    {"set_song", "{'tempo': 133, 'title': 'New'}"},
    {"add_channel", "{'plugin': 'gl.kick', 'name': 'More'}"},
    {"remove_channel", "{'channel': 2}"},
    {"remove_pattern", "{'pattern': 1}"},
    {"add_plugin", "{'mixer': 1, 'plugin': 'gl.reverb'}"},
    {"set_notes", "{'pattern': 1, 'channel': 3, 'notes': [{'start': 0, 'length': 1, 'pitch': 60}]}"},
    {"arrangement", "{'action': 'add', 'name': 'B'}"},
    {"batch", "{'calls': [{'tool': 'set_song', 'arguments': {'tempo': 90}}, {'tool': 'add_marker', 'arguments': {'position': 4, 'name': 'Here'}}]}"},
    {"run_script", "{'code': 'function apply()\\nlocal c = project.channels.add(\\\"Scripted\\\")\\nproject.selection.setChannels({1, 2})\\nproject.selection.setPattern(2)\\nproject.selection.setTime(0, 4)\\nend'}"},
};

void nothingLeft() {
  for (const bool saved : {true, false}) {
    Document doc;
    fill(doc);
    Assistant a(doc);
    doc.editSong("mine 1", [](Song& s) { s.swing = 0.1f; });
    doc.editSong("mine 2", [](Song& s) { s.swing = 0.2f; });
    doc.undo();
    if (saved) doc.markSaved();
    a.host.isPlaying = true, a.host.pos = 480, a.host.selStart = 96, a.host.selEnd = 192;
    a.host.channels = {doc.song().channels[2].id}, a.host.pattern = doc.song().patterns[0].id, a.host.mixer = doc.song().mixer[1].id;
    a.host.clips = {doc.song().playlist[0].id};
    const State was = stateOf(a);
    const std::string tag = saved ? " (saved project)" : " (changed project)";
    for (const auto& [tool, args] : kCalls) {
      const bool ok = !a.fails(tool, args);
      expect(ok && a.env.proposals.size() == 1, (std::string("propose: waits: ") + tool + tag).c_str());
      expect(stateOf(a) == was, (std::string("propose: song, steps, mark, selection, pattern and transport as before: ") + tool + tag).c_str());
      if (!a.env.proposals.empty()) discardProposal(a.env, a.env.proposals.front().id);
      expect(stateOf(a) == was && a.env.proposals.empty(), (std::string("discard: all as before: ") + tool + tag).c_str());
      a.env.proposals.clear();
    }
    // Two waiting, one after the other: each is measured on the song as it is, none sees the other.
    a.call("set_song", "{'tempo': 90}");
    a.call("add_marker", "{'position': 8, 'name': 'Two'}");
    expect(a.env.proposals.size() == 2 && stateOf(a) == was, ("two proposals: all as before" + tag).c_str());
    // Failing halfway: a script that changed something and then stops, a batch whose second call is wrong.
    a.env.proposals.clear();
    expect(a.fails("run_script", "{'code': 'function apply()\\nproject.song.setTempo(77)\\nproject.channels.add(\\\"Scripted\\\")\\nerror(\\\"stop\\\")\\nend'}") && a.env.proposals.empty() && stateOf(a) == was,
           ("a script that stops halfway leaves nothing" + tag).c_str());
    expect(a.fails("batch", "{'calls': [{'tool': 'set_song', 'arguments': {'tempo': 90}}, {'tool': 'remove_channel', 'arguments': {'channel': 99}}]}") && a.env.proposals.empty() && stateOf(a) == was,
           ("a batch that fails halfway leaves nothing" + tag).c_str());
    // A script allowed to play the song still doesn't, while its changes are only proposed.
    a.host.allowTransport = true;
    const Json r = a.call("run_script", "{'code': 'function apply()\\nproject.transport.stop()\\nend'}");
    expect(jsonStringify(r).find("Allow changes") != std::string::npos && stateOf(a) == was, ("a script does not stop the song" + tag).c_str());
  }
}

void oneStep() {
  for (const auto& [tool, args] : kCalls) {
    Document doc;
    fill(doc);
    Assistant a(doc);
    const Song before = doc.song();
    const size_t at = doc.history().position();
    a.call(tool, args);
    const std::string title = a.env.proposals.empty() ? "" : a.env.proposals.front().title;
    const Song after = a.env.proposals.empty() ? Song() : a.env.proposals.front().after;
    expect(a.accept() && doc.song() == after && doc.history().position() == at + 1 && doc.history().undoLabel() == "AI: " + title && !title.empty(),
           (std::string("accept: one step with its name: ") + tool).c_str());
    doc.undo();
    expect(doc.song() == before && doc.history().position() == at, (std::string("accept, undo: as before: ") + tool).c_str());
    doc.redo();
    expect(doc.song() == after && doc.history().position() == at + 1, (std::string("accept, redo: there again: ") + tool).c_str());
  }
  // Two waiting, both accepted: the second fits on the first.
  Document doc;
  fill(doc);
  Assistant a(doc);
  const size_t at = doc.history().position();
  a.call("set_song", "{'tempo': 90}");
  a.call("add_marker", "{'position': 8, 'name': 'Two'}");
  expect(a.accept() && a.accept() && doc.song().tempo == 90 && doc.song().markers.size() == 1 && doc.history().position() == at + 2, "two accepted: both there, a step each");
}

// The user goes on working between the proposal and the answer.
void movedOn() {
  struct Case {
    const char *tool, *args, *what;
    std::function<void(Document&)> user;
    bool fits;
  };
  const auto name = [](Document& d, size_t i, const char* n) { d.editChannel(d.song().channels[i].id, "name", [n](Channel& c) { c.name = n; }); };
  const Case cases[] = {
      {"edit_channel", "{'channel': 3, 'name': 'Sub'}", "another channel renamed", [&](Document& d) { name(d, 0, "Boom"); }, true},
      {"edit_channel", "{'channel': 3, 'name': 'Sub'}", "a channel added at the end", [](Document& d) { d.addChannel("New", "gl.kick"); }, true},
      {"edit_channel", "{'channel': 3, 'name': 'Sub'}", "an earlier channel removed", [](Document& d) { d.removeChannel(d.song().channels[0].id), d.addChannel("New", "gl.kick"); }, false},
      {"remove_channel", "{'channel': 1}", "the channel itself removed", [](Document& d) { d.removeChannel(d.song().channels[0].id); }, false},
      {"duplicate", "{'channel': 2}", "the channels in another order", [](Document& d) { d.editSong("move", [](Song& s) { std::swap(s.channels[0], s.channels[1]); }); }, false},
      {"edit_pattern", "{'pattern': 2, 'name': 'Verse'}", "an earlier pattern removed", [](Document& d) { d.clonePattern(d.song().patterns[1].id), d.removePattern(d.song().patterns[0].id); }, false},
      {"set_parameter", "{'channel': 1, 'param': 'volume', 'value': 0.2}", "another instrument on the channel", [](Document& d) { d.setChannelPlugin(d.song().channels[0].id, "gl.kick"); }, false},
      {"arrangement", "{'action': 'remove', 'arrangement': 3}", "an earlier arrangement removed", [](Document& d) { d.editSong("arr", [](Song& s) { removeArrangement(s, 1); }); }, false},
      {"arrangement", "{'action': 'add', 'name': 'Copy', 'copyCurrent': true}", "another arrangement shown", [](Document& d) { d.editSong("arr", [](Song& s) { selectArrangement(s, 1); }); }, false},
      {"set_song", "{'tempo': 99}", "a channel removed, which it does not speak of", [](Document& d) { d.removeChannel(d.song().channels[0].id); }, true},
  };
  for (const Case& c : cases) {
    Document doc;
    fill(doc);
    if (std::string(c.tool) == "arrangement") doc.editSong("arr", [](Song& s) {
      for (const char* n : {"B", "C", "D"}) addArrangement(s, n, false);
      selectArrangement(s, 0);
    });
    Assistant a(doc);
    a.call(c.tool, c.args);
    c.user(doc);
    const Song users = doc.song();
    const size_t at = doc.history().position();
    std::string why;
    const bool done = a.accept(&why);
    expect(done == c.fits, (std::string("accept after ") + c.what + ": " + c.tool + (c.fits ? " fits " : " is refused ") + why).c_str());
    if (c.fits) {
      expect(doc.history().position() == at + 1 && !(doc.song() == users), (std::string("accept after ") + c.what + ": one step").c_str());
      doc.undo();
    } else {
      expect(why.find("Ask the assistant to propose it again") != std::string::npos, (std::string("accept after ") + c.what + ": says what to do").c_str());
    }
    expect(doc.song() == users && doc.history().position() == at, (std::string("accept after ") + c.what + ": the user's work is all there").c_str());
  }
}

// A shared project: Sam sees nothing of a proposal before Alex agrees, and nobody's edit is lost.
void shared() {
  using namespace sim;
  Clock clock;
  Net net(483);
  Peer alex, sam;
  alex.label = "Alex", sam.label = "Sam";
  for (Peer* p : {&alex, &sam}) p->id = crypto::Identity::generate();
  fill(alex.doc);
  alex.folder = tmpDir("k483_propose_a"), sam.folder = tmpDir("k483_propose_b");
  std::string err;
  alex.s = gl::collab::Session::create(alex.doc, config(alex.folder, alex.id, alex.label, &clock), &err);
  net.add(&alex);
  sam.s = gl::collab::Session::join(sam.doc, config(sam.folder, sam.id, sam.label, &clock), ticketOf(*alex.s), &err);
  expect(alex.s && sam.s, ("shared: both are in " + err).c_str());
  if (!alex.s || !sam.s) return;
  alex.s->admitMember(memberOf(sam));
  net.add(&sam);
  net.connect(&alex, &sam);
  const auto sync = [&] { settle(net, {&alex, &sam}, clock); };
  sync();
  alex.doc.editSong("mine 1", [](Song& s) { s.swing = 0.1f; });
  alex.doc.editSong("mine 2", [](Song& s) { s.swing = 0.2f; });
  sync();
  alex.doc.undo();
  sync();
  // Changes sent, counted where Sam gets them (his copy is told of each).
  size_t got = 0;
  uint64_t rev = sam.doc.revision();
  const auto count = [&] {
    sync();
    got += sam.doc.revision() != rev;
    rev = sam.doc.revision();
  };
  Assistant a(alex.doc);
  a.host.pattern = alex.doc.song().patterns[0].id;
  const State was = stateOf(a);
  const uint64_t ops = alex.s->opCount();
  for (const auto& [tool, args] : kCalls) {
    a.call(tool, args);
    count();
    expect(a.env.proposals.size() == 1 && stateOf(a) == was, (std::string("shared, propose: all as before: ") + tool).c_str());
    a.env.proposals.clear();
  }
  a.fails("run_script", "{'code': 'function apply()\\nproject.song.setTempo(77)\\nerror(\\\"stop\\\")\\nend'}");
  count();
  expect(got == 0 && alex.s->opCount() == ops, ("shared, propose: nothing was sent (" + std::to_string(got) + ", " + std::to_string(alex.s->opCount() - ops) + " changes)").c_str());
  expect(songText(alex) == songText(sam), "shared, propose: both have the same song");
  // Sam works on while it waits: accepted, both are there, for both; undone, only the assistant's goes.
  a.call("edit_channel", "{'channel': 3, 'name': 'Sub'}");
  sam.doc.editChannel(sam.doc.song().channels[0].id, "name", [](Channel& c) { c.name = "Boom"; });
  sync();
  expect(a.accept(&err), ("shared: accepted after Sam's edit " + err).c_str());
  sync();
  const auto names = [](const Peer& p) { return p.doc.song().channels[0].name + "," + p.doc.song().channels[2].name; };
  expect(names(alex) == "Boom,Sub" && names(sam) == "Boom,Sub" && songText(alex) == songText(sam), "shared: both edits for both");
  alex.doc.undo();
  sync();
  expect(names(alex) == "Boom,Bass" && names(sam) == "Boom,Bass", ("shared: undo takes back the assistant's only: " + names(sam)).c_str());
  alex.doc.redo();
  sync();
  expect(names(sam) == "Boom,Sub", "shared: redo");
  // Sam takes away a channel its number counted: refused, nothing is lost.
  a.call("edit_channel", "{'channel': 3, 'name': 'Wrong'}");
  sam.doc.removeChannel(sam.doc.song().channels[0].id);
  sync();
  expect(!a.accept(&err) && err.find("propose it again") != std::string::npos, "shared: refused once the numbers mean others");
  sync();
  expect(songText(alex) == songText(sam) && sam.doc.song().channels.size() == 2 && songText(sam).find("Wrong") == std::string::npos, "shared: nothing of Sam's is lost");
}

void otherLevels() {
  bool selected = false;
  for (const auto& [tool, args] : kCalls) {
    Document doc;
    fill(doc);
    Assistant a(doc);
    const State was = stateOf(a);
    a.env.allowEdits = false;
    expect(a.fails(tool, args) && a.env.proposals.empty() && stateOf(a) == was, (std::string("read only: refused, nothing waits: ") + tool).c_str());
    a.env.allowEdits = true, a.env.propose = false;
    expect(!a.fails(tool, args) && doc.history().position() == was.at + 1 && a.env.proposals.empty(), (std::string("allow: at once, one step: ") + tool).c_str());
    selected = selected || (a.host.selectedChannels().size() == 2 && a.host.timeSelection().second > 0);
  }
  expect(selected, "allow: a script selects");
}

}  // namespace

int main() {
  nothingLeft();
  oneStep();
  movedOn();
  shared();
  otherLevels();
  return finish();
}
