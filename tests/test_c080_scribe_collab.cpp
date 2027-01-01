// Gridline - 0.8.0 Scribe phases B-E with a collaborator: audio loaded into a Scribe (replace, a new Scribe), a clip
// sent into Scribe with its trims, a recorded take loaded in, Record armed, render in place, place on the playlist and
// notes to a pattern each reach the other person as the same document, and one undo on the side that made it takes it
// back for both. Two peers wired together in memory (tests/collab/CollabSim.h), fixed seed. Silent.
#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>
#include "Check.h"
#include "collab/CollabSim.h"
#include "core/HeldFeatures.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/SongTools.h"
#include "engine/Export.h"
#include "engine/pitch/ScribeLink.h"
#include "packs/scribe/scribe.h"
#include "packs/scribe/scribe_take.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;
namespace ps = gl::packs::scribe;
namespace tk = gl::packs::scribe::take;
namespace sc = gl::pitch::scribe;

namespace {

struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  explicit Pair(uint32_t seed) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    Song s = makeEmptySong();
    s.ppq = 96;
    s.tempo = 120;
    a.doc.reset(s);
    a.folder = tmpDir("c080_scribe_collab_a");
    b.folder = tmpDir("c080_scribe_collab_b");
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

std::string writeNoise(const std::string& path, double seconds, uint64_t seed) {
  const size_t n = static_cast<size_t>(seconds * 48000);
  AudioBuffer b(2, n);
  uint64_t s = seed;
  for (size_t i = 0; i < n; ++i) {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    b.data[i] = b.data[n + i] = static_cast<float>(static_cast<double>(s >> 11) / 9007199254740992.0 - 0.5);
  }
  fs::create_directories(fs::path(path).parent_path());
  writeWavFile(path, b, 48000, 32);
  return path;
}

// What the two sides must agree on: every Scribe channel's state, mute and mixer track; every clip's place, trims,
// mute and notes; every pattern's notes. (A track's arming and input are each studio's own: not sent.) (Files by name: each side keeps the project's
// audio in its own folder.)
std::string digest(const Song& s) {
  std::string d;
  for (const Channel& c : s.channels) {
    d += std::to_string(c.id) + " " + c.plugin.type + " " + fs::path(c.plugin.data).filename().string() + " " + c.plugin.model + " m" + std::to_string(c.muted) + " x" +
         std::to_string(c.mixerTrack);
    for (float v : c.plugin.params) d += " " + std::to_string(v);
    d += "\n";
  }
  for (const Clip& c : s.playlist)
    d += "clip " + std::to_string(c.id) + " " + std::to_string(c.source) + " " + std::to_string(c.start) + " " + std::to_string(c.length) + " " +
         std::to_string(c.audioStart) + " " + std::to_string(c.audioEnd) + " m" + std::to_string(c.muted) + " " + c.scribe + "\n";
  for (const Pattern& p : s.patterns)
    for (const auto& [ch, notes] : p.notes)
      for (const Note& n : notes) d += "note " + std::to_string(ch) + " " + std::to_string(n.start) + " " + std::to_string(n.pitch) + "\n";
  for (const HarmonyKey& k : s.harmony.keys)
    d += "key " + std::to_string(k.id) + " " + std::to_string(k.pos) + " " + std::to_string(k.root) + " " + std::to_string(k.scale) + "\n";
  return d;
}

Channel scribeChannel(Song& s, const std::string& wav) {
  Channel ch;
  ch.id = s.allocateId();
  ch.name = "Lead";
  ch.plugin = defaultPluginState(ps::kType);
  ch.plugin.data = wav;
  ch.mixerTrack = s.masterId();
  return ch;
}

}  // namespace

int main() {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks it
  const std::string dir = tmpDir("c080_scribe_collab_audio");
  pitch::link::Service::get().setFolders(dir, dir + "/cache");
  const std::string a = writeNoise(dir + "/a.wav", 4, 1), b = writeNoise(dir + "/b.wav", 4, 2), c = writeNoise(dir + "/c.wav", 4, 3);
  Pair t(486);
  Document& d = t.a.doc;
  // the setup: a Scribe with A.wav and a note, an audio clip of C.wav trimmed at both ends, a take group of two passes
  ObjectId scribe = kNoId, clip = kNoId, pass[2] = {kNoId, kNoId};
  d.editSong("setup", [&](Song& s) {
    Channel ch = scribeChannel(s, a);
    sc::Model m;
    m.src = {"", 48000, 4 * 48000, 2};
    sc::NoteEdit e;
    e.id = "a.0";
    e.t0 = 48000, e.t1 = 96000, e.orig = 60, e.pitch = 62;
    m.notes.push_back(e);
    ch.plugin.model = jsonCompact(sc::toJson(m));
    scribe = ch.id;
    s.channels.push_back(ch);
    for (int k = 0; k < 3; ++k) {
      Channel src;
      src.id = s.allocateId();
      src.name = "take";
      src.plugin = defaultPluginState("gl.sampler");
      src.plugin.data = k == 0 ? c : k == 1 ? a : b;
      src.audioClip = true;
      src.mixerTrack = s.masterId();
      s.channels.push_back(src);
      Clip cl;
      cl.id = s.allocateId();
      cl.kind = ClipKind::Audio;
      cl.source = src.id;
      cl.start = 4 * 96;
      cl.length = 4 * 96;
      cl.track = 2 + k;
      cl.audioStart = 0.5;
      cl.audioEnd = k == 0 ? 2.5 : 0;
      if (k > 0) cl.takeGroup = 777, cl.take = k - 1;
      if (static_cast<int>(s.tracks.size()) <= cl.track) s.tracks.resize(static_cast<size_t>(cl.track) + 1);
      s.playlist.push_back(cl);
      (k == 0 ? clip : pass[k - 1]) = cl.id;
    }
  });
  t.sync();
  expect(digest(t.b.doc.song()) == digest(d.song()), "setup: both sides hold the same song");
  if (digest(t.b.doc.song()) != digest(d.song())) std::printf("A:\n%s\nB:\n%s\n", digest(d.song()).c_str(), digest(t.b.doc.song()).c_str());

  struct Step {
    const char* name;
    std::function<bool()> run;
    std::function<void()> prep;  // (made before the step: not part of what its undo takes back)
  };
  std::string why;
  ObjectId newScribe = kNoId;
  // K-477 H7: "From the song's key" on the instrument and on the clip's own edits, and the key it takes
  auto keyFromSong = [](Document& doc, ObjectId id) {
    sc::Model m;
    Json j;
    const Channel* x = doc.song().channel(id);
    return x && jsonParse(x->plugin.model, j) && sc::fromJson(j, m) && m.g.fromSong;
  };
  auto fromSong = [&](bool on) {
    d.editChannel(scribe, on ? "key from the song" : "own key", [on](Channel& x) {
      sc::Model m;
      Json j;
      if (jsonParse(x.plugin.model, j)) sc::fromJson(j, m);
      m.g.fromSong = on;
      x.plugin.model = jsonCompact(sc::toJson(m));
    });
    return keyFromSong(d, scribe) == on;
  };
  const std::vector<Step> steps = {
      {"key from the song", [&] { return fromSong(true); }, {}},
      {"the song's key, which Scribe follows", [&] {
         return d.editHarmony("song key", [](Harmony& h, Song& ids) {
           HarmonyKey k;
           k.id = ids.allocateId(), k.root = 7;
           h.keys = {k};
         });
       }, {}},
      {"its own key again", [&] { return fromSong(false); }, {}},
      {"load audio (replace)", [&] { return tk::loadAudio(d, scribe, b); }, {}},
      {"load audio (a new Scribe)", [&] { return (newScribe = tk::newScribe(d, scribe, c, -1)) != kNoId; }, {}},
      {"a clip sent into Scribe with its trims", [&] { return tk::sendClip(d, clip, scribe, -1, dir + "/Rendered", 48000, &why) == scribe; }, {}},
      {"Record armed", [&] { return tk::armRecord(d, scribe, true, &why); }, {}},
      {"a recorded take loaded in", [&] { return tk::loadTake(d, scribe, pass[1]); }, {}},
      {"render in place", [&] { return tk::renderInPlace(d, scribe, dir + "/Rendered", &why) != kNoId; }, {}},
      {"place on the playlist", [&] { return tk::placeOnPlaylist(d, scribe, &why) != kNoId; }, {}},
      {"notes to a pattern", [&] { return tk::notesToPattern(d, scribe, "gl.synth", &why) != kNoId; },
       [&] {
         // (the take's model: one note at 1-2 s of the audio)
         d.editChannel(scribe, "notes", [&](Channel& x) {
           sc::Model m;
           m.src = {"", 48000, 4 * 48000, 2};
           sc::NoteEdit e;
           e.id = "a.0";
           e.t0 = 48000, e.t1 = 96000, e.orig = 60, e.pitch = 62;
           m.notes.push_back(e);
           x.plugin.model = jsonCompact(sc::toJson(m));
         });
         t.sync();
       }},
  };
  for (const Step& st : steps) {
    if (st.prep) st.prep();
    const std::string before = digest(d.song());
    const bool ok = st.run();
    expect(ok, (std::string(st.name) + ": made (" + why + ")").c_str());
    t.sync();
    const std::string after = digest(d.song());
    expect(after != before && digest(t.b.doc.song()) == after, (std::string(st.name) + ": reaches the collaborator").c_str());
    if (std::string(st.name) == "the song's key, which Scribe follows") {
      auto keyIn = [&](const Song& s) {
        sc::Model m;
        Json j;
        const Channel* x = s.channel(scribe);
        if (x && jsonParse(x->plugin.model, j)) sc::fromJson(j, m);
        const std::vector<HarmonySpan> spans = ops::harmonyTimeline(s, 4 * 96);
        sc::applySongKey(m, spans.data(), static_cast<int>(spans.size()), 0);
        return m.g.songKey;
      };
      expect(keyIn(d.song()) == 7 && keyIn(t.b.doc.song()) == 7, "key from the song: both sides snap to the song's G");
    }
    if (std::string(st.name) == "Record armed") {  // (the arming stays on this computer; the routing it made is shared)
      const Channel* ca = d.song().channel(scribe);
      const Channel* cb = t.b.doc.song().channel(scribe);
      const MixerTrack* ma = ca ? d.song().mixerTrack(ca->mixerTrack) : nullptr;
      const MixerTrack* mb = cb ? t.b.doc.song().mixerTrack(cb->mixerTrack) : nullptr;
      expect(ma && mb && ma->armed && !mb->armed && ca->mixerTrack == cb->mixerTrack,
             "Record armed: the Scribe's own mixer track reaches the collaborator, the arming stays on this computer");
    }
    d.undo();
    t.sync();
    expect(digest(d.song()) == before && digest(t.b.doc.song()) == before, (std::string(st.name) + ": one undo takes it back for both").c_str());
    d.redo();
    t.sync();
    expect(digest(t.b.doc.song()) == after, (std::string(st.name) + ": redo reaches the collaborator").c_str());
  }
  tk::recordTargets().clear();
  pitch::link::Service::get().waitIdle(30000);
  return finish();
}
