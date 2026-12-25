// Gridline — K-581: a recording for a locked playlist track goes to a free one and the locked track stays as it is.
//  1. audio: the nearest plain track below that is free for the whole take, else a new one at the end; one undo step;
//  2. loop passes stay together, in take lanes of their own (not in the locked track's take group);
//  3. several armed inputs aimed at locked tracks do not land on each other, nor on a take that stays;
//  4. a punched take for a locked track cuts nothing on it;
//  5. MIDI in Song mode: the same, also for loop takes, take folders and a take that runs into a clip further on;
//  7. Deck performances;  8. notes recorded over a pad whose clip is on a locked track;
//  6. unlocked, everything lands where it always did.
#include <cstdlib>
#include <filesystem>
#include <string>
#include "Check.h"
#include "core/ClipLock.h"
#include "core/Document.h"
#include "core/NoteTools.h"
#include "core/MidiRecord.h"
#include "core/Perform.h"
#include "core/TrackModes.h"
#include "engine/AudioRecord.h"
#include "packs/platter/platter.h"

using namespace gl;

namespace {

std::string gDir;

struct Rig {
  Document doc;
  ObjectId pat = kNoId, chan = kNoId;
  std::vector<ObjectId> mix;
  Rig() {
    doc.reset(makeEmptySong());
    pat = doc.song().patterns[0].id;
    chan = doc.addChannel("lead", "gl.synth");
    doc.editSong("set-up", [&](Song& s) {
      s.tracks.assign(8, PlaylistTrack{});
      while (s.mixer.size() < 5) {
        MixerTrack m;
        m.id = s.allocateId();
        s.mixer.push_back(m);
      }
      for (size_t i = 1; i < s.mixer.size(); ++i) mix.push_back(s.mixer[i].id), s.mixer[i].name = "In " + std::to_string(i);
    });
  }
  ObjectId clip(int track, Tick start, Tick len) {
    const Document::PastLocks any(doc);
    return doc.addClip(pat, track, start, len);
  }
  ObjectId audio(int track, Tick start, Tick len, ObjectId group = kNoId) {
    ObjectId id = kNoId;
    const Document::PastLocks any(doc);
    doc.editSong("audio", [&](Song& s) {
      Clip c;
      c.id = id = s.allocateId(), c.kind = ClipKind::Audio, c.source = chan, c.track = track, c.start = start, c.length = len, c.audioEnd = 60, c.takeGroup = group;
      s.playlist.push_back(c);
    });
    return id;
  }
  void lock(int track) { ops::setTrackLocked(doc, track, true); }
  std::vector<Clip> on(int track) const {
    std::vector<Clip> v;
    for (const Clip& c : doc.song().playlist)
      if (c.track == track) v.push_back(c);
    return v;
  }
  TakeCommitResult commit(const std::vector<RecordedTake>& takes, bool lanes = true, double punch = 0) {
    TakeCommitOptions o;
    o.dir = gDir, o.sampleRate = 48000, o.lanes = lanes, o.punchFade = punch;
    TakeCommitResult r;
    const Document::PastLocks recorded(doc);  // (as the app does: never lost)
    doc.editSong("Record audio", [&](Song& s) { r = commitTakes(s, takes, o); });
    return r;
  }
};

// `bars` of sound from bar `bar` (120 BPM, 4/4: 2 s a bar).
RecordedTake take(const Rig& r, size_t mixer, double bar, double bars, int pass = 0) {
  RecordedTake t;
  t.mixer = r.mix[mixer], t.pass = pass, t.done = true;
  t.startTick = bar * static_cast<double>(r.doc.song().barTicks());
  const double sec = bars * static_cast<double>(r.doc.song().barTicks()) * 60.0 / (r.doc.song().tempo * r.doc.song().ppq);
  t.L.assign(static_cast<size_t>(sec * 48000), 0.25f), t.R = t.L;
  return t;
}

int trackOf(const Rig& r, ObjectId clip) {
  const Clip* c = r.doc.song().clip(clip);
  return c ? c->track : -1;
}

void audioTakes() {
  const Tick bar = Rig().doc.song().barTicks();
  {
    Rig r;
    r.audio(0, 0, 8 * bar);
    r.clip(1, 3 * bar, bar);  // free where the take starts, not where it ends
    r.lock(0), r.lock(2);
    const std::vector<Clip> was = r.on(0);
    const uint64_t at = r.doc.history().stateSerial();
    const size_t steps = r.doc.history().position();
    const TakeCommitResult t = r.commit({take(r, 0, 1, 2.5)});
    expect(t.clips.size() == 1 && trackOf(r, t.clips[0]) == 3, "1: past the track with a clip later on, and past the empty locked one");
    expect(t.lockedFrom == std::vector<int>{0} && t.tracks == std::vector<int>{3}, "1: the result says from where to where");
    expect(r.on(0) == was, "1: the locked track stays as it is");
    expect(r.doc.history().position() == steps + 1, "1: one undo step");
    r.doc.undo();
    expect(r.doc.history().stateSerial() == at && r.doc.song().playlist.size() == 2, "1: undo takes it back");
  }
  {
    Rig r;
    for (int t = 1; t < 8; ++t) r.clip(t, 0, 8 * bar);
    r.clip(0, 0, bar), r.lock(0);
    const TakeCommitResult t = r.commit({take(r, 0, 2, 1)});
    expect(trackOf(r, t.clips.at(0)) == 8 && r.doc.song().tracks.size() == 9, "1: none free: a new track at the end");
    r.doc.undo();
    expect(r.doc.song().tracks.size() == 8, "1: undo takes the new track away too");
  }
  for (bool lanes : {true, false}) {
    Rig r;
    const ObjectId g = 777;
    r.audio(0, 0, 4 * bar, g), r.lock(0);
    const std::vector<Clip> was = r.on(0);
    const TakeCommitResult t = r.commit({take(r, 0, 1, 1, 0), take(r, 0, 1, 1, 1), take(r, 0, 1, 1, 2)}, lanes);
    const Song& s = r.doc.song();
    const ObjectId own = s.clip(t.clips.at(0))->takeGroup;
    expect(own != g && own != kNoId && s.clip(t.clips[1])->takeGroup == own && s.clip(t.clips[2])->takeGroup == own, "2: the passes are a take group of their own");
    if (lanes) expect(trackOf(r, t.clips[0]) == 1 && trackOf(r, t.clips[1]) == 1 && trackOf(r, t.clips[2]) == 1 && s.tracks[1].takeLanes, "2: all of them on one track, in lanes");
    else expect(trackOf(r, t.clips[0]) == 3 && trackOf(r, t.clips[1]) == 1 && trackOf(r, t.clips[2]) == 2, "2: stacked: the first below the others, none on another");
    expect(r.on(0) == was && !s.tracks[0].takeLanes, "2: the locked group stays as it is");
  }
  {
    Rig r;  // inputs 1-3 on tracks 1-3; 1 and 2 locked, 3 not
    r.clip(0, 0, bar), r.clip(1, 0, bar), r.lock(0), r.lock(1);
    const TakeCommitResult t = r.commit({take(r, 0, 1, 1), take(r, 1, 1, 1), take(r, 2, 1, 1)});
    expect(trackOf(r, t.clips.at(2)) == 2, "3: the unlocked track's take is where it belongs");
    expect(trackOf(r, t.clips[0]) == 3 && trackOf(r, t.clips[1]) == 4, "3: the locked ones' takes on a track each below it");
    // The live picture (one take at a time) shows the same.
    Rig q;
    q.lock(0), q.lock(1);
    const std::vector<RecordedTake> takes = {take(q, 0, 1, 1), take(q, 1, 1, 1), take(q, 2, 1, 1)};
    TakeCommitOptions o;
    o.sampleRate = 48000;
    expect(takePlacement(q.doc.song(), takes, 0, o).track == 3 && takePlacement(q.doc.song(), takes, 1, o).track == 4 && takePlacement(q.doc.song(), takes, 2, o).track == 2, "3: drawn live where they land");
  }
  for (bool lock : {true, false}) {
    Rig r;
    r.audio(0, 0, 8 * bar);
    if (lock) r.lock(0);
    const std::vector<Clip> was = r.on(0);
    RecordedTake p = take(r, 0, 2, 1);
    p.punchIn = p.punchOut = true, p.punchInTick = p.startTick, p.punchOutTick = p.startTick + static_cast<double>(bar);
    const TakeCommitResult t = r.commit({p}, true, 0.02);
    if (lock) expect(r.on(0) == was && trackOf(r, t.clips.at(0)) == 1, "4: a punch for a locked track cuts nothing there");
    else expect(r.on(0).size() == 3 && trackOf(r, t.clips.at(0)) == 0, "6: a punch on an unlocked track replaces the audio, as before");
  }
}

void notes(Rig& r, NoteRecorder& n, double from, double to) {
  const auto bar = static_cast<double>(r.doc.song().barTicks());
  for (double b = from; b < to - 0.01; b += 0.5) {
    n.position(r.doc, b * bar);
    n.noteOn(r.doc, r.chan, 60, 100, b * bar);
    n.noteOff(r.doc, r.chan, 60, (b + 0.25) * bar);
  }
  n.position(r.doc, to * bar - 1);
}

void midiTakes() {
  const Tick bar = Rig().doc.song().barTicks();
  for (bool lock : {true, false}) {
    Rig r;
    r.clip(1, 0, 4 * bar);
    r.clip(2, 0, bar);         // busy where the take starts
    r.clip(3, 3 * bar, bar);   // busy where it ends
    if (lock) r.lock(1), r.lock(4);
    const std::vector<Clip> was = r.on(1);
    const size_t steps = r.doc.history().position();
    NoteRecorder n;
    RecordSetup st;
    st.track = 1, st.takeFolder = true;
    n.beginSong(r.doc, r.pat, RecordOptions{}, st);
    notes(r, n, 0, 4);
    n.end(r.doc, 4.0 * static_cast<double>(bar));
    const ObjectId c = n.takeClip();
    if (!lock) {
      expect(trackOf(r, c) == 1 && n.lockedFrom() == -1 && r.doc.song().clip(c)->takeGroup != kNoId, "6: MIDI on an unlocked track: a take folder there, as before");
      continue;
    }
    expect(trackOf(r, c) == 5, "5: free for the whole take (track 4 has a clip later on, 5 is locked)");
    expect(n.lockedFrom() == 1 && n.takeClips() == std::vector<ObjectId>{c}, "5: and it can be told");
    expect(r.on(1) == was && r.doc.song().clip(c)->takeGroup == kNoId, "5: the locked track stays, no take folder with it");
    expect(r.doc.song().clipLength(*r.doc.song().clip(c)) >= 4 * bar, "5: the whole take is there");
    expect(r.doc.history().position() == steps + 1, "5: one undo step");
    r.doc.undo();
    expect(r.doc.song().playlist.size() == 3, "5: undo takes it back");
  }
  {
    Rig r;  // two recorders at once, both for locked tracks; and an empty locked track is no free one
    r.lock(0), r.lock(1), r.lock(2);
    NoteRecorder a, b;
    RecordSetup sa, sb;
    sa.track = 0, sb.track = 1;
    a.beginSong(r.doc, r.pat, RecordOptions{}, sa), b.beginSong(r.doc, r.pat, RecordOptions{}, sb);
    notes(r, a, 0, 1);
    b.joinStep(a.step());
    notes(r, b, 0, 1);
    a.end(r.doc, static_cast<double>(bar)), b.end(r.doc, static_cast<double>(bar));
    expect(trackOf(r, a.takeClip()) == 3 && trackOf(r, b.takeClip()) == 4, "5: two recordings for locked tracks do not land on each other");
    NoteRecorder c;
    c.beginSong(r.doc, r.pat, RecordOptions{}, {});
    notes(r, c, 0, 1);
    c.end(r.doc, static_cast<double>(bar));
    expect(trackOf(r, c.takeClip()) == 5 && c.lockedFrom() == -1, "5: a recording for no track in particular skips locked ones, and says nothing");
  }
  {
    Rig r;  // loop recording, a take per pass
    r.lock(1);
    RecordOptions o;
    o.takes = true;
    RecordSetup st;
    st.track = 1, st.loopStart = 0, st.loopEnd = bar;
    NoteRecorder n;
    n.beginSong(r.doc, r.pat, o, st);
    notes(r, n, 0, 1), notes(r, n, 0, 1);
    n.end(r.doc, static_cast<double>(bar));
    expect(n.takeClips().size() == 2 && trackOf(r, n.takeClips()[0]) == 2 && trackOf(r, n.takeClips().back()) == 3 && r.on(1).empty(), "5: loop takes stack below, none on the locked track");
  }
}

// A recording that runs into a clip further on: the app's notice names the track its clip is on afterwards.
void movesOnAtStop() {
  const Tick bar = Rig().doc.song().barTicks();
  Rig r;
  r.lock(0);
  r.clip(1, 2 * bar, bar);
  const size_t steps = r.doc.history().position();
  NoteRecorder n;
  RecordSetup st;
  st.track = 0;
  n.beginSong(r.doc, r.pat, RecordOptions{}, st);
  notes(r, n, 0, 1);
  expect(trackOf(r, n.takeClip()) == 1, "5: while it is short, the take is on the nearest free track");
  notes(r, n, 1, 3);
  n.end(r.doc, 3.0 * static_cast<double>(bar));
  expect(trackOf(r, n.takeClip()) == 2 && r.on(1).size() == 1, "5: it ran into a clip there: at the stop it moves on");
  expect(n.takeClips() == std::vector<ObjectId>{n.takeClip()} && n.lockedFrom() == 0, "5: the notice names the clip's own track, the last one");
  expect(r.doc.history().position() == steps + 1, "5: still one undo step");
  r.doc.undo();
  expect(r.doc.song().playlist.size() == 1 && r.on(1).size() == 1, "5: one undo takes the whole recording back");
  r.doc.redo();
  expect(trackOf(r, n.takeClip()) == 2, "5: redo puts it where it ended up");
}

void deckPasses() {
  namespace pl = packs::platter;
  const Tick bar = Rig().doc.song().barTicks();
  for (bool lock : {true, false})
    for (bool clips : {false, true}) {
      Rig r;
      const ObjectId deck = r.doc.addChannel("Decks", pl::kType);
      r.doc.editSong("", [&](Song& s) { s.tracks[0].mode = TrackMode::Instrument, s.tracks[0].channel = deck; });
      if (trackmodes::instrumentTrackOf(r.doc.song(), deck) != 0) return expect(false, "7: the deck has its instrument track");
      r.clip(1, 2 * bar, bar);
      if (lock) r.lock(0), r.lock(2);
      pl::Performance perf;
      perf.startTick = 0, perf.endTick = static_cast<double>(4 * bar);
      for (int p = 0; p < 2; ++p) {
        pl::PerfLane l;
        l.param = p;
        l.points = {pl::PerfPoint{0, 0.2, 0, AutoShape::Hold}, pl::PerfPoint{static_cast<double>(bar), 0.8, 0, AutoShape::Hold}};
        perf.clips.push_back(l);
      }
      const size_t steps = r.doc.history().position();
      r.doc.beginGroup("Record a deck performance");
      const pl::PassWritten w = pl::writePass(r.doc, deck, perf, kNoId, clips);
      r.doc.endGroup();
      const std::string tag = clips ? " (a clip per control)" : "";
      expect(w.clips.size() == (clips ? 2U : 1U), ("7: the Deck performance is written" + tag).c_str());
      if (!clips) expect(trackOf(r, w.clips.at(0)) == (lock ? 3 : 0) && w.lockedFrom == (lock ? 0 : -1), "7: a Deck performance for a locked track goes to a free one, else to its own");
      if (clips) expect(trackOf(r, w.clips.at(0)) == (lock ? 3 : 2) && trackOf(r, w.clips.at(1)) == (lock ? 4 : 3), "7: its clips skip locked tracks");
      if (lock) expect(r.on(0).empty() && r.on(2).empty(), ("7: nothing on the locked tracks" + tag).c_str());
      expect(r.doc.history().position() == steps + 1, ("7: one undo step" + tag).c_str());
      r.doc.undo();
      expect(r.doc.song().playlist.size() == 1, ("7: undo takes it back" + tag).c_str());
    }
}

void layers() {
  Rig r;
  const ObjectId c = r.clip(0, 0, 384);
  r.clip(1, 0, 384);
  r.lock(0);
  const std::vector<Clip> was = r.on(0);
  const ObjectId a = perform::layerAsClip(r.doc, c, {{r.chan, {Note(0, 24, 60, 100)}}}), b = perform::layerAsClip(r.doc, c, {{r.chan, {Note(48, 24, 62, 100)}}});
  expect(trackOf(r, a) == 2 && trackOf(r, b) == 3 && r.on(0) == was, "8: passes recorded over a locked pad are clips on free tracks");
  const Pattern* p = r.doc.song().pattern(r.doc.song().clip(b)->pattern);
  expect(p && p->notes.count(r.chan) && p->notes.at(r.chan).size() == 1 && p->notes.at(r.chan)[0].start == 48, "8: with the notes as played");
  // the passes of one record: the first makes the clip, the next are its layers
  const size_t steps = r.doc.history().position(), clips = r.doc.song().playlist.size();
  {
    const double L = 384;
    expect(perform::passesEnded(100, 8, 108, L) == 0 && perform::passesEnded(380, 8, 4, L) == 1, "8: the loop came round once, or not yet");
    expect(perform::passesEnded(100, 384, 100, L) == 1 && perform::passesEnded(200, 300, 116, L) == 1 && perform::passesEnded(233, 1700, 13, L) == 5,
           "8: every round counts, however long the screen stood still");
    expect(perform::passesEnded(100, 384 * 3 + 150, 100, L) == 3 && perform::passesEnded(100, 384 * 3 - 150, 100, L) == 3, "8: also when the tempo changed on the way");
    expect(perform::passesEnded(350, 0, 20, L) == 1 && perform::passesEnded(20, 0, 350, L) == 0 && perform::passesEnded(0, 5, 5, 0) == 0, "8: a jump of the playhead");
  }
  const ObjectId in = perform::recordPass(r.doc, c, kNoId, {{r.chan, {Note(0, 24, 60, 100)}}});
  for (int k = 0; k < 3; ++k) expect(perform::recordPass(r.doc, c, in, {{r.chan, {Note(24, 24, 62, 100)}}}) == in, "8: the next passes go into the first one's clip");
  expect(in != kNoId && in != c && r.doc.song().playlist.size() == clips + 1 && r.doc.song().clip(in)->layers.size() == 3 && r.on(0) == was, "8: as its layers, the locked clip as it was");
  expect(perform::recordPass(r.doc, c, in, {}) == kNoId && r.doc.history().position() == steps + 4, "8: one undo step for each pass, none for an empty one");
  r.doc.undo();
  expect(r.doc.song().clip(in)->layers.size() == 2, "8: undo takes the last pass back");
  for (int k = 0; k < 40; ++k) perform::recordPass(r.doc, c, in, {{r.chan, {Note(24, 24, 62, 100)}}});
  expect(perform::layersFull(*r.doc.song().clip(in)) && r.doc.song().playlist.size() == clips + 1, "8: a full clip takes no more and no other clip is made");
  r.lock(trackOf(r, in));
  const ObjectId other = perform::recordPass(r.doc, c, in, {{r.chan, {Note(0, 24, 60, 100)}}});
  expect(other != kNoId && other != in && !cliplock::locked(r.doc.song(), other), "8: its track locked meanwhile: a new clip");
  r.doc.removeClip(other);
  expect(perform::recordPass(r.doc, c, other, {{r.chan, {Note(0, 24, 60, 100)}}}) != kNoId, "8: deleted meanwhile: a new clip");
  const ObjectId open = r.clip(1, 768, 384);
  expect(perform::recordPass(r.doc, open, kNoId, {{r.chan, {Note(0, 24, 60, 100)}}}) == open && r.doc.song().clip(open)->layers.size() == 1, "8: an unlocked clip gets the layer itself");
}

}  // namespace

int main() {
  gDir = (std::filesystem::temp_directory_path() / ("gridline-k581-" + std::to_string(std::rand()))).string();
  std::filesystem::create_directories(gDir);
  audioTakes();
  midiTakes();
  movesOnAtStop();
  deckPasses();
  layers();
  std::error_code ec;
  std::filesystem::remove_all(gDir, ec);
  return finish();
}
