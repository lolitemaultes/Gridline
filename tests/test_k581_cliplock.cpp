// Gridline — K-581: a locked playlist track keeps its clips as they are.
//  1. every clip operation, on a pattern, an audio and an automation clip of a locked track: the locked track's
//     clips are the same after it, no history step is left, and the refusal names the track;
//  2. a mixed selection changes the clips that are free and leaves the locked ones;
//  3. insert space, delete space: refused only when a locked track has a clip that would move or be cut;
//  4. still works on a locked track: the clip's name, a take's rating, the notes of its pattern, the track itself
//     (moved, unlocked, deleted), another arrangement;
//  5. undo and redo of an edit made before locking, a collaborator's version of the song, a restored version;
//  8. the clips of an arrangement that is not shown: their pattern, channel and automation stay, by whichever way;
//  9. what goes through a lock: a new tempo (the clip keeps its audio, or its bars), another PPQ, a relinked sample;
// 10. a refused time mode counts nothing as switched;
// 11. a command that picks the track for its new clip passes over the locked ones (recorded automation, MIDI import,
//     a pattern's automation as a clip);
//  6. MCP: a clear error, nothing changed, and it works once the assistant has unlocked the track.
#include <cmath>
#include <cstdio>
#include <functional>
#include <set>
#include <string>
#include "Check.h"
#include "core/Arrangements.h"
#include "core/ClipLock.h"
#include "core/ClipSources.h"
#include "core/Document.h"
#include "core/Grouping.h"
#include "core/HistoryTimeline.h"
#include "core/Mcp.h"
#include "core/MenuOps.h"
#include "core/MidiFile.h"
#include "core/MidiImport.h"
#include "core/MidiRecord.h"
#include "core/MenuOpsExtra.h"
#include "core/MenuParity.h"
#include "core/NoteTools.h"
#include "core/ProjectInterop.h"
#include "core/ProjectScript.h"
#include "core/WavWriter.h"
#include "engine/Chop.h"
#include "engine/ClipFields.h"
#include "engine/ClipOps.h"

using namespace gl;

namespace {

struct Set {
  Document doc;
  ObjectId pat = kNoId, chan = kNoId, pc = kNoId, ac = kNoId, uc = kNoId, uc2 = kNoId, freeClip = kNoId;
  int warned = -1;
  std::vector<std::string> kept;  // not deleted, by name
  explicit Set(bool lock = true) {
    doc.reset(makeEmptySong());
    pat = doc.song().patterns[0].id;
    chan = doc.addChannel("lead", "gl.sampler");
    doc.setNotes(pat, chan, {Note(0, 24, 62, 100), Note(96, 24, 66, 100)});
    pc = doc.addClip(pat, 1, 0, 768);
    freeClip = doc.addClip(pat, 0, 0, 768);
    doc.editSong("set-up", [&](Song& s) {
      if (s.tracks.size() < 4) s.tracks.resize(4);
      s.tracks[1].name = "Drums";
      auto add = [&](ClipKind k, ObjectId source, Tick at) {
        Clip c;
        c.id = s.allocateId(), c.kind = k, c.source = source, c.track = 1, c.start = at, c.length = 384;
        if (k == ClipKind::Audio) c.audioEnd = 1.0;
        s.playlist.push_back(c);
        return c.id;
      };
      ac = add(ClipKind::Audio, chan, 768);
      AutomationClip a;
      a.id = s.allocateId(), a.owner = chan, a.index = 0;
      a.points = {AutoPoint{}, AutoPoint{}};
      a.points[1].pos = 384, a.points[1].value = 1.0f;
      s.automations.push_back(a);
      uc = add(ClipKind::Automation, a.id, 1152);
      uc2 = add(ClipKind::Automation, a.id, 1536);
    });
    if (lock) ops::setTrackLocked(doc, 1, true);
    doc.onLocked = [this](const std::string&, const std::string& name) {
      warned = doc.lockedTrack();
      if (!name.empty()) kept.push_back(name);
    };
  }
};

std::vector<Clip> on(const Song& s, int track) {
  std::vector<Clip> v;
  for (const Clip& c : s.playlist)
    if (c.track == track) v.push_back(c);
  return v;
}

struct Op {
  const char* name;
  std::function<void(Set&)> run;
};

const std::vector<Op>& walk() {
  using clipfields::Field;
  static const std::vector<Op> v = {
      {"move", [](Set& x) { x.doc.editClip(x.pc, "move clip", [](Clip& c) { c.start = 96; }); }},
      {"to another track", [](Set& x) { x.doc.editClip(x.pc, "move clip", [](Clip& c) { c.track = 0; }); }},
      {"onto the locked track", [](Set& x) { x.doc.editClip(x.freeClip, "move clip", [](Clip& c) { c.track = 1; }); }},
      {"length", [](Set& x) { x.doc.setClipLength(x.pc, 96); }},
      {"add", [](Set& x) { x.doc.addClip(x.pat, 1, 4000); }},
      {"remove", [](Set& x) { x.doc.removeClip(x.pc); }},
      {"delete", [](Set& x) { ops::removeClips(x.doc, {x.pc, x.ac, x.uc}); }},
      {"clear the track", [](Set& x) { ops::clearPlaylistTrack(x.doc, 1); }},
      {"duplicate", [](Set& x) { ops::duplicateClips(x.doc, {x.pc, x.ac, x.uc}); }},
      {"make unique", [](Set& x) { ops::makeClipUnique(x.doc, x.pc); }},
      {"make the sample unique", [](Set& x) { ops::makeAudioClipUnique(x.doc, x.ac); }},
      {"merge", [](Set& x) { ops::mergeClips(x.doc, {x.pc}); }},
      {"split at repeats", [](Set& x) { ops::chopClip(x.doc, x.pc, 384); }},
      {"split by channel", [](Set& x) { x.doc.setNotes(x.pat, x.doc.addChannel("two", "gl.synth"), {Note(0, 24, 62, 100)}), x.warned = -1, ops::splitClipByChannel(x.doc, x.pc); }},
      {"slice", [](Set& x) { ops::sliceClip(x.doc, x.pc, 96); }},
      {"slice an automation clip", [](Set& x) { ops::sliceClip(x.doc, x.uc, 1248); }},
      {"slice at", [](Set& x) { ops::sliceAt(x.doc, 96, 1); }},
      {"chop", [](Set& x) { ops::chopClips(x.doc, {x.pc}, 96); }},
      {"mute", [](Set& x) { ops::muteClips(x.doc, {x.pc, x.ac, x.uc}, 1); }},
      {"pitch", [](Set& x) { ops::pitchAudioClips(x.doc, {x.ac}, 100.0f); }},
      {"reverse", [](Set& x) { ops::reverseAudioClips(x.doc, {x.ac}); }},
      {"time mode", [](Set& x) { ops::setAudioClipTimeMode(x.doc, {x.ac}, 1); }},
      {"merge automation", [](Set& x) { ops::mergeAutomationClips(x.doc, {x.uc, x.uc2}); }},
      {"group", [](Set& x) { ops::groupClips(x.doc, {x.pc, x.ac}); }},
      {"gain", [](Set& x) { clipfields::set(x.doc, {x.ac}, x.ac, Field::GainDb, -6); }},
      {"pan", [](Set& x) { clipfields::set(x.doc, {x.ac}, x.ac, Field::Pan, 50); }},
      {"cents", [](Set& x) { clipfields::set(x.doc, {x.ac}, x.ac, Field::Cents, 20); }},
      {"fade in", [](Set& x) { clipfields::set(x.doc, {x.ac}, x.ac, Field::FadeIn, 0.2); }},
      {"loop", [](Set& x) { x.doc.editSong("loop clip", [&](Song& s) { setClipsLoop(s, {x.pc, x.ac}, true); }); }},
      {"slice at the grid", [](Set& x) { x.doc.editSong("chop clips", [&](Song& s) { chop::sliceAtGrid(s, {x.pc}, 96); }); }},
      {"insert space", [](Set& x) { ops::insertSpace(x.doc, 96, 384); }},
      {"delete space", [](Set& x) { ops::deleteSpace(x.doc, 96, 384); }},
      {"insert space on the tracks", [](Set& x) { x.doc.editSong("insert space", [](Song& s) { chop::insertSpace(s, 96, 384, {}); }); }},
      {"duplicate time", [](Set& x) { x.doc.editSong("duplicate time selection", [](Song& s) { chop::duplicateRange(s, 0, 384, {}); }); }},
      {"delete its pattern", [](Set& x) { x.doc.removePattern(x.pat); }},
      {"delete its channel", [](Set& x) { x.doc.removeChannel(x.chan); }},
  };
  return v;
}

}  // namespace

int main() {
  for (const Op& op : walk()) {
    {
      Set x(false);
      const std::vector<Clip> was = on(x.doc.song(), 1);
      op.run(x);
      expect(!(on(x.doc.song(), 1) == was), (std::string("1: ") + op.name + " changes the clips of a track that is not locked").c_str());
    }
    Set x;
    const std::vector<Clip> was = on(x.doc.song(), 1);
    op.run(x);
    expect(on(x.doc.song(), 1) == was, (std::string("1: ") + op.name + " leaves a locked track's clips").c_str());
    expect(x.warned == 1, (std::string("1: ") + op.name + " says which track is locked").c_str());
  }
  {  // no half-made history step
    Set x;
    const uint64_t at = x.doc.history().stateSerial();
    ops::removeClips(x.doc, {x.pc});
    ops::muteClips(x.doc, {x.pc}, 1);
    ops::insertSpace(x.doc, 0, 96);
    expect(x.doc.history().stateSerial() == at, "1: a refused edit leaves no history step");
  }
  {  // 2
    Set x;
    const std::vector<Clip> was = on(x.doc.song(), 1);
    ops::muteClips(x.doc, {x.pc, x.freeClip}, 1);
    expect(x.doc.song().clip(x.freeClip)->muted && on(x.doc.song(), 1) == was, "2: mute: the free clip only");
    expect(x.warned == -1, "2: a mixed selection does not warn");
    ops::removeClips(x.doc, {x.pc, x.freeClip});
    expect(!x.doc.song().clip(x.freeClip) && on(x.doc.song(), 1) == was, "2: delete: the free clip only");
  }
  {  // 3
    Set x;
    expect(ops::insertSpace(x.doc, 1920, 384) && x.warned == -1, "3: space after the locked clips can be inserted");
    const std::vector<Clip> was = on(x.doc.song(), 1);
    x.doc.editSong("insert space", [](Song& s) { chop::insertSpace(s, 96, 384, {0}); });
    expect(x.warned == -1 && on(x.doc.song(), 0).size() == 2 && on(x.doc.song(), 1) == was, "3: space on the other tracks can be inserted");
  }
  {  // 4
    Set x;
    x.doc.editClip(x.pc, "rename region", [](Clip& c) { c.name = "Verse"; });
    expect(x.doc.song().clip(x.pc)->name == "Verse", "4: the clip's name can change");
    x.doc.setNotes(x.pat, x.chan, {Note(0, 24, 70, 100)});
    expect(x.doc.song().pattern(x.pat)->notes.at(x.chan).size() == 1, "4: the notes of its pattern can change");
    ops::movePlaylistTrack(x.doc, 1, -1);
    expect(x.doc.song().tracks[0].locked && x.doc.song().clip(x.pc)->track == 0 && x.doc.song().clip(x.freeClip)->track == 1, "4: the track moves with its clips");
    ops::insertPlaylistTrack(x.doc, 0);
    expect(x.doc.song().tracks[1].locked && x.doc.song().clip(x.pc)->track == 1, "4: a track can be inserted above it");
    ops::clonePlaylistTrack(x.doc, 1);
    expect(on(x.doc.song(), 2).size() == 4, "4: the track can be cloned");
    x.doc.editSong("new arrangement", [](Song& s) { selectArrangement(s, addArrangement(s, "B", false)); });
    expect(x.doc.song().playlist.empty(), "4: another arrangement can be shown");
    x.doc.undo();
    expect(x.warned == -1, "4: none of these warns");
    ops::deletePlaylistTrack(x.doc, 1);
    expect(!x.doc.song().clip(x.pc), "4: the track itself can be deleted");
    Set y;
    ops::setTrackLocked(y.doc, 1, false);
    ops::removeClips(y.doc, {y.pc});
    expect(!y.doc.song().clip(y.pc), "4: unlocked, the clip can be deleted");
  }
  {  // 5
    Set x(false);
    x.doc.editClip(x.pc, "move clip", [](Clip& c) { c.start = 96; });
    ops::setTrackLocked(x.doc, 1, true);
    x.doc.undo();
    x.doc.undo();
    expect(x.doc.song().clip(x.pc)->start == 0, "5: undo of a move made before locking restores the clip");
    x.doc.redo();
    x.doc.redo();
    expect(x.doc.song().clip(x.pc)->start == 96 && x.doc.song().tracks[1].locked, "5: redo makes it again");
    Song theirs = x.doc.song();
    theirs.clip(x.pc)->start = 192;
    x.doc.replaceSong(theirs);
    expect(x.doc.song().clip(x.pc)->start == 192, "5: a collaborator's edit arrives");
    history::saveCheckpoint(x.doc, "one", "2026-12-22T00:00:00Z");
    const std::string id = x.doc.song().historyCheckpoints.back().id;
    ops::setTrackLocked(x.doc, 1, false);
    x.doc.editClip(x.pc, "move clip", [](Clip& c) { c.start = 288; });
    ops::setTrackLocked(x.doc, 1, true);
    std::string err;
    expect(history::restoreCheckpoint(x.doc, id, &err) && x.doc.song().clip(x.pc)->start == 192, "5: a saved version comes back over a locked track");
    expect(x.warned == -1, "5: none of these warns");
  }
  {  // 6
    Set x;
    script::SimpleProjectHost host{x.doc};
    mcp::Environment env{x.doc, host};
    mcp::Session session{env};
    int id = 1;
    auto rpc = [&](const std::string& method, const std::string& params) {
      return session.handle(std::string("{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id++) + ",\"method\":\"" + method + "\",\"params\":" + params + "}"));
    };
    rpc("initialize", "{\"protocolVersion\":\"2025-06-18\",\"clientInfo\":{\"name\":\"k581\"}}");
    auto call = [&](const std::string& tool, const std::string& args) { return rpc("tools/call", "{\"name\":\"" + tool + "\",\"arguments\":" + args + "}"); };
    const std::vector<Clip> was = on(x.doc.song(), 1);
    const uint64_t at = x.doc.history().stateSerial();
    for (const char* args : {"\"start\": 2", "\"muted\": true", "\"length\": 1", "\"track\": 1", "\"loop\": true"}) {
      const std::string r = call("edit_clip", "{\"clip\": " + std::to_string(x.pc) + ", " + args + "}");
      expect(r.find("\"isError\":true") != std::string::npos && r.find("playlist track 2 (Drums) is locked") != std::string::npos, "6: edit_clip fails and names the track");
      if (r.find("is locked") == std::string::npos) std::printf("#  %s\n", r.c_str());
    }
    const std::string rm = call("remove_clip", "{\"clip\": " + std::to_string(x.pc) + "}"), ad = call("add_clip", "{\"pattern\": 1, \"track\": 2, \"start\": 40}");
    expect(rm.find("is locked") != std::string::npos && ad.find("is locked") != std::string::npos, "6: remove_clip and add_clip fail the same way");
    expect(on(x.doc.song(), 1) == was && x.doc.history().stateSerial() == at, "6: nothing changed");
    expect(x.warned == -1, "6: the assistant's refusal is no notice to the person");
    call("patch", "{\"path\": \"track/2\", \"set\": {\"locked\": false}}");
    call("edit_clip", "{\"clip\": " + std::to_string(x.pc) + ", \"start\": 2}");
    expect(x.doc.song().clip(x.pc)->start == 2 * x.doc.song().ppq, "6: unlocked by the assistant, the clip moves");
  }
  {  // 7: several deleted at once: the others go, the kept ones are named
    Set x;
    const ObjectId p2 = x.doc.addPattern("Fill", 1, 16), c2 = x.doc.addChannel("pad", "gl.synth");
    const std::string held = x.doc.song().pattern(x.pat)->name;
    expect(ops::deleteClipSources(x.doc, ClipKind::Pattern, {x.pat, p2}) == 1 && !x.doc.song().pattern(p2) && x.doc.song().pattern(x.pat), "7: the free pattern goes, the locked one stays");
    expect(x.kept == std::vector<std::string>{held}, "7: the kept pattern is named");
    x.kept.clear();
    expect(ops::removeChannels(x.doc, {x.chan, c2}) && !x.doc.song().channel(c2) && x.doc.song().channel(x.chan), "7: the free channel goes, the locked clip's stays");
    expect(x.kept == std::vector<std::string>{"lead"}, "7: the kept channel is named");
    x.kept.clear();
    const ObjectId a = x.doc.song().automations.front().id;
    expect(ops::deleteClipSources(x.doc, ClipKind::Automation, {a}) == 0 && x.kept.size() == 1, "7: an automation clip on a locked track stays and is named");
  }
  {  // 8: locked clips of a parked arrangement
    struct Way {
      const char* name;
      std::function<void(Set&)> run;
    };
    const std::vector<Way> ways = {
        {"delete its pattern", [](Set& x) { x.doc.removePattern(x.pat); }},
        {"delete its channel", [](Set& x) { x.doc.removeChannel(x.chan); }},
        {"delete pattern sources", [](Set& x) { ops::deleteClipSources(x.doc, ClipKind::Pattern, {x.pat}); }},
        {"delete its automation clip", [](Set& x) { ops::deleteClipSources(x.doc, ClipKind::Automation, {x.doc.song().automations.front().id}); }},
        {"an edit of the whole song", [](Set& x) { x.doc.editSong("delete clips", [](Song& s) { for (auto& a : s.arrangements) a.playlist.clear(); }); }},
    };
    for (const Way& w : ways)
      for (const bool lock : {false, true}) {
        Set x(true);
        x.doc.addPattern("Other", 1, 16);
        // The lock is on the copy's track; the shown arrangement has none and no clip left.
        x.doc.editSong("new arrangement", [](Song& s) { addArrangement(s, "Radio edit", true); });
        ops::setTrackLocked(x.doc, 1, false);
        ops::removeClips(x.doc, {x.pc, x.ac, x.uc, x.uc2, x.freeClip});
        if (!lock) x.doc.editSong("unlock", [](Song& s) { for (auto& a : s.arrangements) for (auto& t : a.tracks) t.locked = false; });
        expect(x.doc.song().playlist.empty(), "8: set-up: nothing is shown");
        x.warned = -1, x.kept.clear();
        const Song was = x.doc.song();
        const uint64_t at = x.doc.history().stateSerial();
        w.run(x);
        if (!lock) {
          expect(!(x.doc.song() == was), (std::string("8: ") + w.name + ": done when no track of the arrangement is locked").c_str());
          continue;
        }
        expect(x.doc.song() == was && x.doc.history().stateSerial() == at, (std::string("8: ") + w.name + ": refused for a locked track of an arrangement not shown").c_str());
        expect(x.doc.lockedText().find("Radio edit") != std::string::npos, (std::string("8: ") + w.name + ": names the arrangement").c_str());
      }
    Set x;
    x.doc.editSong("new arrangement", [](Song& s) { addArrangement(s, "Radio edit", true), addArrangement(s, "Third", true); });
    x.warned = -1;
    x.doc.editSong("reorder arrangement", [](Song& s) { moveArrangement(s, 2, 1); });
    expect(x.warned == -1 && arrangementName(x.doc.song(), 1) == "Third", "8: arrangements can be put in another order");
    x.doc.editSong("delete arrangement", [](Song& s) { removeArrangement(s, 2); });
    expect(x.warned == -1 && arrangementCount(x.doc.song()) == 2, "8: and one of them deleted");
  }
  {  // 9: what a lock lets through
    const std::string wav = "k581_tempo.wav";
    AudioBuffer b(1, 44100 * 2);
    for (size_t i = 0; i < b.frames; ++i) b.data[i] = 0.3f * std::sin(static_cast<float>(i) * 0.05f);
    expect(writeWav(wav, b, 44100, 16), "9: set-up: a sample of 2 s");
    Set x;
    ops::setTrackLocked(x.doc, 1, false);
    ObjectId fixed = kNoId, follows = kNoId;
    x.doc.editSong("set-up", [&](Song& s) {
      s.channel(x.chan)->plugin.data = wav;
      s.tempo = 120;
      for (int k = 0; k < 2; ++k) {
        Clip c;
        c.id = s.allocateId(), c.kind = ClipKind::Audio, c.source = x.chan, c.track = 1, c.start = 3840 + k * 1920, c.length = s.ppq * 4, c.audioEnd = 2.0;
        if (k) c.syncBpm = 120, c.tempoLock = true;
        (k ? follows : fixed) = c.id;
        s.playlist.push_back(c);
      }
    });
    ops::setTrackLocked(x.doc, 1, true);
    x.warned = -1;
    const Song was = x.doc.song();
    x.doc.setParam(songParam(SongParam::Tempo), 60.0, false);
    const Song slow = x.doc.song();
    expect(slow.tempo == 60 && x.warned == -1, "9: the tempo changes over a locked track");
    expect(slow.clip(follows)->length == was.clip(follows)->length && slow.clip(follows)->start == was.clip(follows)->start, "9: a clip that follows the tempo keeps its bars");
    expect(std::abs(slow.clip(fixed)->length - was.clip(fixed)->length / 2) <= 1, "9: one that does not keeps its 2 seconds");
    x.doc.undo();
    expect(x.doc.song() == was, "9: undo: as before");
    x.doc.redo();
    expect(x.doc.song() == slow, "9: redo: again");
    x.doc.undo();
    x.doc.editSong("set tempo", [](Song& s) { s.tempo = 60; });
    expect(x.doc.song() == slow && x.warned == -1, "9: the same as an edit of the whole song");
    x.doc.undo();
    const int ppq = x.doc.song().ppq;
    expect(x.doc.setPpq(ppq * 2) && x.doc.song().ppq == ppq * 2 && x.doc.song().clip(x.ac)->start == 1536 && x.warned == -1, "9: another PPQ: the clips stay at their beats");
    x.doc.undo();
    x.doc.editSong("relink samples", [&](Song& s) { relinkFiles(s, {{wav, "moved.wav"}}); });
    expect(x.doc.song().channel(x.chan)->plugin.data == "moved.wav" && x.warned == -1, "9: a relinked sample reaches a locked clip");
    std::remove(wav.c_str());
  }
  {  // 10
    Set x;
    const std::vector<Clip> was = on(x.doc.song(), 1);
    expect(ops::setAudioClipTimeMode(x.doc, {}, 1) == 0 && on(x.doc.song(), 1) == was && x.warned == 1, "10: refused: no channel counts as switched");
  }
  {  // 11: tracks 0 and 1 are in use, 2 is empty and locked
    auto rig = [](Set& x) {
      ops::setTrackLocked(x.doc, 2, true);
      x.warned = -1;
    };
    auto landed = [](const Song& s, ClipKind k, const std::set<ObjectId>& had) {
      int t = -1;
      for (const Clip& c : s.playlist)
        if (c.kind == k && !had.count(c.id)) t = c.track;
      return t;
    };
    auto ids = [](const Song& s) {
      std::set<ObjectId> v;
      for (const Clip& c : s.playlist) v.insert(c.id);
      return v;
    };
    Set x;
    rig(x);
    std::set<ObjectId> had = ids(x.doc.song());
    NoteRecorder rec;
    RecordOptions o;
    o.autoTarget = AutoRecordTarget::AutomationClips;
    rec.beginPattern(x.doc, x.pat, o, 384);
    rec.noteOn(x.doc, x.chan, 60, 100, 0);
    rec.pedal(x.chan, true, 10);
    rec.noteOff(x.doc, x.chan, 60, 24);
    rec.pedal(x.chan, false, 96);
    rec.end(x.doc, 120);
    expect(landed(x.doc.song(), ClipKind::Automation, had) == 3 && x.warned == -1, "11: recorded automation is kept, on the next free track");
    Set y;
    rig(y);
    had = ids(y.doc.song());
    MidiFileData m;
    MidiTrack t;
    MidiNote n;
    n.start = 0, n.length = 48, n.pitch = 60, n.velocity = 100;
    t.notes.push_back(n);
    m.tracks.push_back(t);
    MidiImportOptions io;
    io.placeInPlaylist = true;
    y.doc.editSong("import MIDI", [&](Song& s) { importMidiIntoSong(s, m, "tune", io); });
    expect(landed(y.doc.song(), ClipKind::Pattern, had) == 3 && y.warned == -1, "11: an imported MIDI file lands on the next free track");
    Set z;
    rig(z);
    had = ids(z.doc.song());
    z.doc.editPattern(z.pat, "events", [&](Pattern& p) {
      PatternAutomation l;
      l.owner = z.chan, l.index = 0;
      l.points = {AutoPoint{}, AutoPoint{}};
      l.points[1].pos = 96, l.points[1].value = 1.0f;
      p.automation.push_back(l);
    });
    expect(ops::laneToAutomationClip(z.doc, z.pat, z.chan, 0) != kNoId && landed(z.doc.song(), ClipKind::Automation, had) == 3 && z.warned == -1, "11: a pattern's automation as a clip too");
  }
  {  // 12: what a command reports comes from the edit's result
    Document d;
    d.reset(makeEmptySong());
    d.editSong("set up", [](Song& x) {
      x.tracks.resize(3);
      x.tracks[1].name = "Drums";
      Clip c;
      c.id = x.allocateId(), c.pattern = x.patterns[0].id, c.track = 1, c.length = 384;
      x.playlist.push_back(c);
      x.tracks[1].locked = true;
    });
    const Song before = d.song();
    const EditResult no = d.editSong("move", [](Song& x) { x.playlist[0].start = 96; });
    expect(!no && no.reason == "This track is locked: Drums" && d.song() == before, "12: a refused edit gives its reason and changes nothing");
    const EditResult yes = d.editSong("rename", [](Song& x) { x.tracks[2].name = "Bass"; });
    expect(yes && yes.reason.empty() && d.song().tracks[2].name == "Bass", "12: an edit that is made gives none");
    const EditResult many = d.attempt([&] {
      d.addClip(d.song().patterns[0].id, 2, 0, 384);
      d.removeClip(d.song().playlist[0].id);
    });
    expect(!many && many.reason == no.reason, "12: a command of several edits is refused when one of them is");
    expect(d.attempt([&] { d.addClip(d.song().patterns[0].id, 0, 0, 384); }), "12: and done when none is");
  }
  return finish();
}
