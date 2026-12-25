// Gridline - K-524: record with no track ready asks to set one up. See RecordSetup.h.
#include "RecordSetup.h"
#include <set>
#include "Document.h"
#include "I18n.h"
#include "MenuOps.h"
#include "TrackModes.h"

namespace gl::recsetup {

Ask decide(const Facts& f) {
  if (!f.recordOn || !f.rolling) return Ask::No;  // recording does not start
  if (!f.recAudio) return Ask::No;                // audio is not recorded at all: nothing to set up
  if (f.trackReady) return Ask::No;               // a track records already
  if (f.quietStart) return Ask::No;               // not this person's own Record and Play
  if (!f.askSetting || f.declined) return Ask::No;
  if (!f.hasInput) return Ask::NoInputNotice;
  return Ask::Question;
}

Input defaultInput(int deviceChannels) { return Input{0, deviceChannels != 1}; }

bool offerable(const Song& s, ObjectId mixer) {
  const MixerTrack* m = s.mixerTrack(mixer);
  return m && mixer != s.masterId() && !m->recordSafe;
}

ObjectId freeInsert(const Song& s) {
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (offerable(s, s.mixer[i].id) && ops::mixerTrackIsFree(s, s.mixer[i].id)) return s.mixer[i].id;
  return kNoId;
}

bool canAddInsert(const Song& s) { return static_cast<int>(s.mixer.size()) <= kMaxMixerInserts; }

namespace {

bool hasClips(const Song& s, int track) {
  for (const auto& c : s.playlist)
    if (c.track == track) return true;
  return false;
}

// An audio track of the current arrangement whose linked mixer track may be armed.
bool audioTrackOffered(const Song& s, int t) {
  if (t < 0 || t >= static_cast<int>(s.tracks.size()) || trackmodes::modeOf(s, t) != TrackMode::Audio) return false;
  return offerable(s, s.tracks[static_cast<size_t>(t)].mixer);
}

Target insertTarget(ObjectId m) {
  Target t;
  t.mixer = m;
  return t;
}

Target trackTarget(const Song& s, int t) {
  Target r;
  r.track = t;
  r.mixer = s.tracks[static_cast<size_t>(t)].mixer;
  return r;
}

}  // namespace

std::vector<Target> targets(const Song& s, bool linkedTracks, int selectedTrack) {
  std::vector<Target> out;
  if (linkedTracks) {
    int first = audioTrackOffered(s, selectedTrack) ? selectedTrack : -1;
    for (int t = 0; t < static_cast<int>(s.tracks.size()) && first < 0; ++t)
      if (audioTrackOffered(s, t) && !hasClips(s, t)) first = t;
    if (first >= 0) out.push_back(trackTarget(s, first));
    for (int t = 0; t < static_cast<int>(s.tracks.size()); ++t)
      if (t != first && audioTrackOffered(s, t)) out.push_back(trackTarget(s, t));
    // A new audio track: first when no audio track was free, else last.
    Target n;
    n.newTrack = true;
    if (first < 0) out.insert(out.begin(), n);
    else out.push_back(n);
    return out;
  }
  const ObjectId free = freeInsert(s);
  Target nm;
  nm.newMixer = true;
  if (free != kNoId) out.push_back(insertTarget(free));
  if (canAddInsert(s)) out.push_back(nm);
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (s.mixer[i].id != free && offerable(s, s.mixer[i].id)) out.push_back(insertTarget(s.mixer[i].id));
  return out;
}

Target defaultTarget(const Song& s, bool linkedTracks, int selectedTrack) {
  const std::vector<Target> t = targets(s, linkedTracks, selectedTrack);
  return t.empty() ? Target{} : t.front();
}

std::string audioName(const Song& s) {
  std::set<std::string> used;
  for (const auto& m : s.mixer) used.insert(m.name);
  for (const auto& t : s.tracks) used.insert(t.name);
  for (int n = 1;; ++n) {
    std::string name = "Audio " + std::to_string(n);
    if (!used.count(name)) return name;
  }
}

namespace {

ObjectId addInsert(Song& s) {
  if (!canAddInsert(s)) return kNoId;
  MixerTrack t;
  t.id = s.allocateId();
  t.sends.push_back({s.masterId(), 1.0f, false});
  s.mixer.push_back(t);
  return t.id;
}

bool fail(std::string* why, const char* text) {
  if (why) *why = text;
  return false;
}

// The mixer track takes the input, the arm and (with its default name) "Audio N".
void armMixer(Song& s, ObjectId id, const Input& in) {
  const std::string name = audioName(s);
  MixerTrack& m = *s.mixerTrack(id);
  m.input = in.first;
  m.inputStereo = in.stereo;
  m.armed = true;
  if (m.name.empty()) m.name = name;
}

}  // namespace

bool setUp(Document& d, const Target& t, const Input& in, Result* out, std::string* why) {
  if (in.first < 0) return fail(why, i18n::N_("Choose an input to record from."));
  const Song& s0 = d.song();
  if (t.newTrack) {
    // A dry run first, so a failure leaves no undo step.
    if (trackmodes::usedTrackCount(s0) >= kMaxPlaylistTracks) return fail(why, i18n::N_("There is no room for another track."));
    if (freeInsert(s0) == kNoId && !canAddInsert(s0)) return fail(why, i18n::N_("There is no free mixer track for a new audio track."));
  } else if (t.newMixer) {
    if (!canAddInsert(s0)) return fail(why, i18n::N_("There is no room for another mixer track."));
  } else {
    const MixerTrack* m = s0.mixerTrack(t.mixer);
    if (!m || t.mixer == s0.masterId()) return fail(why, i18n::N_("That mixer track is gone."));
    if (m->recordSafe) return fail(why, i18n::N_("That track is record safe."));
    if (t.track >= 0 && (trackmodes::modeOf(s0, t.track) != TrackMode::Audio || s0.tracks[static_cast<size_t>(t.track)].mixer != t.mixer))
      return fail(why, i18n::N_("That track no longer records through this mixer track."));
  }
  Result r;
  bool ok = true;
  d.beginGroup(kUndoLabel);
  if (t.newTrack) {
    r.track = trackmodes::addAudioTrack(d);
    ok = r.track >= 0;
    if (ok) {
      const ObjectId linked = d.song().tracks[static_cast<size_t>(r.track)].mixer;
      if (!offerable(d.song(), linked)) {  // (it took a record-safe free insert: another one)
        d.editSong(kUndoLabel, [&](Song& s) {
          ObjectId m = freeInsert(s);
          if (m == kNoId) m = addInsert(s);
          ok = m != kNoId && trackmodes::makeAudioTrack(s, r.track, m, why);
        });
      }
    }
    if (ok) r.mixer = d.song().tracks[static_cast<size_t>(r.track)].mixer;
  }
  if (ok) {
    d.editSong(kUndoLabel, [&](Song& s) {
      if (t.newMixer) r.mixer = addInsert(s);
      else if (!t.newTrack) r.mixer = t.mixer, r.track = t.track;
      if (r.mixer == kNoId || !s.mixerTrack(r.mixer)) {
        ok = false;
        return;
      }
      armMixer(s, r.mixer, in);
      // A linked track with no name follows its mixer track.
      if (r.track >= 0 && s.tracks[static_cast<size_t>(r.track)].name.empty()) s.tracks[static_cast<size_t>(r.track)].name = s.mixerTrack(r.mixer)->name;
    });
  }
  d.endGroup(false);
  if (!ok) {
    if (why && why->empty()) *why = i18n::N_("The track could not be set up.");
    return false;
  }
  if (out) *out = r;
  return true;
}

}  // namespace gl::recsetup
