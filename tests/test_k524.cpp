// Gridline - K-524: record with no track ready asks to set one up. The pure decision (each condition
// alone flips it) and the set-up edit (the track picked, the input mono or stereo, the name, one undo
// step, record-safe tracks skipped, no free track).
#include <string>
#include <vector>
#include "Check.h"
#include "core/Document.h"
#include "core/RecordSetup.h"
#include "core/TrackModes.h"

using namespace gl;
using recsetup::Ask;

namespace {

void decision() {
  const recsetup::Facts base;  // record on, rolling, audio filter on, nothing armed, an input, asking
  expect(recsetup::decide(base) == Ask::Question, "decide: the beginner trap asks");
  auto flip = [&](const char* what, auto change, Ask want) {
    recsetup::Facts f = base;
    change(f);
    expect(recsetup::decide(f) == want, what);
  };
  flip("decide: record button off: no question", [](recsetup::Facts& f) { f.recordOn = false; }, Ask::No);
  flip("decide: transport not rolling in a recording mode: no question", [](recsetup::Facts& f) { f.rolling = false; }, Ask::No);
  flip("decide: audio filter off: no question", [](recsetup::Facts& f) { f.recAudio = false; }, Ask::No);
  flip("decide: a track records already: no question", [](recsetup::Facts& f) { f.trackReady = true; }, Ask::No);
  flip("decide: no audio input at all: the notice, not the question", [](recsetup::Facts& f) { f.hasInput = false; }, Ask::NoInputNotice);
  flip("decide: Don't ask again: no question", [](recsetup::Facts& f) { f.askSetting = false; }, Ask::No);
  flip("decide: Record without audio answered for this project: no question", [](recsetup::Facts& f) { f.declined = true; }, Ask::No);
  flip("decide: MCP / script / OSC / collaborator start: no question", [](recsetup::Facts& f) { f.quietStart = true; }, Ask::No);
  // The notice never shows where the question would not have: a quiet start, the filter off, asked not to.
  recsetup::Facts f = base;
  f.hasInput = false;
  f.quietStart = true;
  expect(recsetup::decide(f) == Ask::No, "decide: no input and a quiet start: nothing");
  f.quietStart = false;
  f.askSetting = false;
  expect(recsetup::decide(f) == Ask::No, "decide: no input and Don't ask again: nothing");
}

Song studioSong(int inserts) {
  Song s = makeEmptySong();
  while (static_cast<int>(s.mixer.size()) < inserts + 1) {
    MixerTrack m;
    m.id = s.allocateId();
    m.sends.push_back({s.masterId(), 1.0f, false});
    s.mixer.push_back(m);
  }
  return s;
}

void inputs() {
  expect(recsetup::defaultInput(1).first == 0 && !recsetup::defaultInput(1).stereo, "input: a one-channel device gives mono In 1");
  expect(recsetup::defaultInput(2).stereo && recsetup::defaultInput(8).stereo, "input: two or more channels give the first pair");
  expect(recsetup::defaultInput(0).stereo, "input: no device open yet gives the first pair (as arming does)");
}

void studio() {
  Song s = studioSong(6);
  s.mixer[1].name = "Drums";                                   // in use (named)
  s.mixer[2].recordSafe = true;                                // free but record safe
  s.mixer[3].slots[0].plugin.type = "gl.eq";                   // in use (an effect)
  Document d(s);
  const recsetup::Target t = recsetup::defaultTarget(d.song(), false);
  expect(t.mixer == d.song().mixer[4].id && !t.newMixer, "studio: the next free insert, past the record-safe one");
  for (const auto& x : recsetup::targets(d.song(), false))
    expect(x.newMixer || x.mixer != d.song().mixer[2].id, "studio: a record-safe insert is never offered");
  const size_t undo0 = d.history().position();
  const Song before = d.song();
  recsetup::Result r;
  expect(recsetup::setUp(d, t, recsetup::defaultInput(2), &r), "studio: set up");
  const MixerTrack* m = d.song().mixerTrack(r.mixer);
  expect(m && m->armed && m->input == 0 && m->inputStereo && m->records(), "studio: armed with In 1 - In 2: it records");
  expect(m && m->name == "Audio 1", "studio: named Audio 1 (it had its default name)");
  expect(d.history().position() == undo0 + 1, "studio: one undo step");
  expect(d.history().undoLabel() == recsetup::kUndoLabel, "studio: labelled Set up a track for recording");
  expect(d.undo() && d.song().mixer == before.mixer && d.song().tracks == before.tracks, "studio: undo restores everything");
  // Mono: a one-channel device.
  expect(recsetup::setUp(d, t, recsetup::defaultInput(1), &r) && !d.song().mixerTrack(r.mixer)->inputStereo, "studio: a mono device gives a mono input");
  // The next set-up names the next one Audio 2, and takes the next free insert.
  const recsetup::Target t2 = recsetup::defaultTarget(d.song(), false);
  expect(t2.mixer == d.song().mixer[5].id, "studio: the next free insert after that one");
  expect(recsetup::setUp(d, t2, {0, true}, &r) && d.song().mixerTrack(r.mixer)->name == "Audio 2", "studio: the next one is Audio 2");
  // A named track keeps its name.
  expect(recsetup::setUp(d, {d.song().mixer[1].id, -1, false, false}, {2, false}, &r) && d.song().mixer[1].name == "Drums" &&
             d.song().mixer[1].input == 2 && !d.song().mixer[1].inputStereo,
         "studio: a named track keeps its name and takes the input chosen (In 3)");
  // Record safe: refused, no undo step.
  const size_t u = d.history().position();
  std::string why;
  expect(!recsetup::setUp(d, {d.song().mixer[2].id, -1, false, false}, {0, true}, nullptr, &why) && !d.song().mixer[2].armed && !why.empty(),
         "studio: a record-safe track is never armed (a reason given)");
  expect(d.history().position() == u, "studio: a refused set-up leaves no undo step");
}

void noFree() {
  Song s = studioSong(2);
  for (size_t i = 1; i < s.mixer.size(); ++i) s.mixer[i].name = "In use " + std::to_string(i);
  Document d(s);
  const recsetup::Target t = recsetup::defaultTarget(d.song(), false);
  expect(t.newMixer, "no free insert: a new mixer track is offered first");
  const size_t n = d.song().mixer.size();
  recsetup::Result r;
  expect(recsetup::setUp(d, t, {0, true}, &r) && d.song().mixer.size() == n + 1 && d.song().mixer.back().id == r.mixer &&
             d.song().mixer.back().armed && d.song().mixer.back().name == "Audio 1",
         "no free insert: a new insert, armed and named");
  expect(d.history().undoLabel() == recsetup::kUndoLabel && d.undo() && d.song().mixer.size() == n, "no free insert: one undo step removes it");
  // Full: no new insert.
  Song full = studioSong(kMaxMixerInserts + 1);
  for (size_t i = 1; i < full.mixer.size(); ++i) full.mixer[i].name = "x";
  expect(!recsetup::canAddInsert(full), "full mixer: no room for another insert");
  bool anyNew = false;
  for (const auto& x : recsetup::targets(full, false)) anyNew = anyNew || x.newMixer;
  expect(!anyNew, "full mixer: no new mixer track offered");
  Document df(full);
  std::string why;
  expect(!recsetup::setUp(df, {kNoId, -1, true, false}, {0, true}, nullptr, &why) && !why.empty(), "full mixer: a new insert is refused with a reason");
}

void linked() {
  Song s = studioSong(8);
  trackmodes::makeClipsStarterTracks(s);  // 1 MIDI, 2 MIDI, 3 Audio, 4 Audio (each audio track on a free insert)
  int a3 = -1, a4 = -1;
  for (int t = 0; t < static_cast<int>(s.tracks.size()); ++t)
    if (trackmodes::modeOf(s, t) == TrackMode::Audio) (a3 < 0 ? a3 : a4) = t;
  expect(a3 >= 0 && a4 > a3, "linked: the starter set has two audio tracks");
  Document d(s);
  recsetup::Target t = recsetup::defaultTarget(d.song(), true);
  expect(t.track == a3 && t.mixer == d.song().tracks[static_cast<size_t>(a3)].mixer, "linked: the first audio track");
  t = recsetup::defaultTarget(d.song(), true, a4);
  expect(t.track == a4, "linked: the selected audio track first");
  expect(recsetup::defaultTarget(d.song(), true, 0).track == a3, "linked: a selected MIDI track is not offered");
  recsetup::Result r;
  const std::string name = d.song().mixerTrack(t.mixer)->name;
  expect(recsetup::setUp(d, t, {0, false}, &r) && r.track == a4 && d.song().mixerTrack(r.mixer)->armed, "linked: the audio track's mixer track armed");
  expect(trackmodes::recordTrack(d.song(), r.mixer) == a4, "linked: the take lands on that audio track");
  expect(d.song().mixerTrack(r.mixer)->name == name, "linked: a track with its own name keeps it");
  expect(d.undo() && !d.song().mixerTrack(t.mixer)->armed, "linked: one undo step");
  // Record safe audio tracks are skipped; with none left, a new audio track.
  d.editSong("safe", [&](Song& x) {
    x.mixerTrack(x.tracks[static_cast<size_t>(a3)].mixer)->recordSafe = true;
    x.mixerTrack(x.tracks[static_cast<size_t>(a4)].mixer)->recordSafe = true;
  });
  t = recsetup::defaultTarget(d.song(), true);
  expect(t.newTrack, "linked: every audio track record safe: a new audio track");
  const size_t undo0 = d.history().position();
  const Song before = d.song();
  expect(recsetup::setUp(d, t, {0, true}, &r) && r.track >= 0 && trackmodes::modeOf(d.song(), r.track) == TrackMode::Audio,
         "linked: a new audio track made");
  expect(d.song().mixerTrack(r.mixer)->armed && trackmodes::recordTrack(d.song(), r.mixer) == r.track, "linked: its mixer track armed; the take lands there");
  expect(!d.song().mixerTrack(r.mixer)->recordSafe, "linked: the new track's mixer track is not record safe");
  expect(d.history().position() == undo0 + 1 && d.history().undoLabel() == recsetup::kUndoLabel, "linked: the new track and the arm are one undo step");
  expect(d.undo() && d.song().tracks == before.tracks && d.song().mixer == before.mixer, "linked: undo removes the new track too");
}

void names() {
  Song s = studioSong(3);
  s.mixer[1].name = "Audio 1";
  s.tracks.resize(3);
  s.tracks[2].name = "Audio 2";
  expect(recsetup::audioName(s) == "Audio 3", "name: the lowest unused Audio N");
}

}  // namespace

int main() {
  decision();
  inputs();
  studio();
  noFree();
  linked();
  names();
  return finish();
}
