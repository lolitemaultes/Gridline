// Gridline - K-524: record with no track ready asks to set one up.
//
// When the record button is on and the transport starts rolling (in either order), the audio record
// filter is on and no mixer track records (none armed with an input), a beginner pressing Record and
// Play would record no audio and get no hint. The app then asks once whether to set up a track. This
// file holds the two pure parts, so they are tested without the app:
//   decide()  the one decision, from facts the app gathers at the moment recording would start;
//   setUp()   the set-up edit: one undo step that gives a mixer track an input, arms it and names it,
//             and in the layouts whose tracks link to mixer tracks (Clips, Tracks) records through
//             an audio track, so the take lands on that track.
#pragma once
#include <string>
#include <vector>
#include "Song.h"

namespace gl {
class Document;
}

namespace gl::recsetup {

// ---- the decision

// What the app knows at the moment the record button is on and the transport rolls.
struct Facts {
  bool recordOn = true;       // the record button is on
  bool rolling = true;        // the transport rolls in a mode that records audio (not Live)
  bool recAudio = true;       // the record filter includes audio
  bool trackReady = false;    // a mixer track records (armed with an input, or an output tap)
  bool hasInput = true;       // an input is open, or the computer has one that can be opened
  bool askSetting = true;     // record.askArm ("Don't ask again" turns it off)
  bool declined = false;      // "Record without audio" was answered for this project, this session
  bool quietStart = false;    // MCP, scripts, OSC, a collaborator, Clips' Session record, a Pads loop
                              // layer, a quick punch already rolling, our own continuation
};

enum class Ask {
  No,             // record as today
  Question,       // ask whether to set up a track
  NoInputNotice,  // nothing to record from: one calm notice instead of the question
};

Ask decide(const Facts& f);

// ---- the set-up edit

// Where the take goes. Studio and the Tracker: a mixer track (an insert). Clips and Tracks: an audio
// track (its linked mixer track records).
struct Target {
  ObjectId mixer = kNoId;  // the insert (kNoId with newMixer / newTrack)
  int track = -1;          // linked layouts: the audio track (-1 with newTrack)
  bool newMixer = false;   // a new insert after the last one
  bool newTrack = false;   // linked layouts: a new audio track (on a free insert of its own)
  bool operator==(const Target& o) const {
    return mixer == o.mixer && track == o.track && newMixer == o.newMixer && newTrack == o.newTrack;
  }
};

struct Input {
  int first = 0;
  bool stereo = true;
};

// The first input, as arming does: the pair, mono when the device has exactly one channel.
Input defaultInput(int deviceChannels);

// True for a mixer track the question may offer: an insert (not Main) that is not record safe.
bool offerable(const Song& s, ObjectId mixer);
// The lowest free insert (nothing routed into it, no effects, default name, not armed, no input)
// that is not record safe; kNoId when none is.
ObjectId freeInsert(const Song& s);
// Whether a new insert may still be added.
bool canAddInsert(const Song& s);

// Every choice, the default first. Not linked: the free insert (or a new insert when none is free
// and there is room), then a new insert, then the other inserts that are not record safe. Linked:
// the selected audio track when it is one, else the first audio track with no clips, then the other
// audio tracks (record-safe ones left out), then a new audio track.
std::vector<Target> targets(const Song& s, bool linkedTracks, int selectedTrack = -1);
Target defaultTarget(const Song& s, bool linkedTracks, int selectedTrack = -1);

// "Audio 1", "Audio 2"...: the lowest number no mixer track or playlist track is named with.
std::string audioName(const Song& s);

struct Result {
  ObjectId mixer = kNoId;  // the armed mixer track
  int track = -1;          // its audio track (linked layouts), else -1
};

// The edit, as ONE undo step "Set up a track for recording": the mixer track takes the input and is
// armed; it is named "Audio N" when it still has its default name; in linked layouts the audio track
// (made when asked) links to it. Never arms a record-safe track. False (nothing changed, no undo
// step) with a reason when the target cannot be set up.
inline constexpr const char* kUndoLabel = "Set up a track for recording";
bool setUp(Document& d, const Target& t, const Input& in, Result* out = nullptr, std::string* why = nullptr);

}  // namespace gl::recsetup
