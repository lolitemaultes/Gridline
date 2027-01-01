// Gridline - Session record in the clip grid and the MIDI track arms (moved from LiveLook, K-534 D4c).
#pragma once
#include <functional>
#include <vector>
#include "../core/Types.h"

namespace gl {
class App;
}

namespace gl::livelook {

// Checkpoint 48 (Clips): Session record as the reference's, with the other clips playing on. Started
// from the control bar (the selected MIDI track: into the clip it plays, else a new clip in its
// selected or first empty slot) or an empty slot's record button (that slot). A new clip is launched
// and grows by bars while it records (up to a scene); a stop keeps its whole bars and it plays on.
// sessionRecordTarget: while the clip plays, what NoteRecorder records into (App::processMidi): its
// pattern, its length and the transport tick of its content's start. sessionRecordFrame: once per frame, the Pads window
// shown or not (launch, start, growth, the end when the transport stops or the track plays another clip).
void startSessionRecord(App& a, int track, int slot);
void stopSessionRecord(App& a);
void sessionRecordFrame(App& a);
double sessionRecordBars(const App& a);  // how far the recording clip has played, in bars (-1: none records)
// K-94: deleting tracks. When one of them is being recorded into, the recording stops first (as its button does) and `run`
// waits until its take is in its slot, so an undo brings the track back with the take; else `run` is called at once.
void afterRecording(App& a, const std::vector<int>& tracks, std::function<void(const std::vector<int>&)> run);
bool sessionRecordTarget(const App& a, ObjectId& pattern, Tick& loopLength, double& origin);
// N47-01: Session record of an armed audio track (its input records while the clips play on), and the
// takes written when it stops: placed in the grid slot (true: they were Clips' and were handled).
bool sessionRecordAudio(const App& a);
bool audioTakesCommitted(App& a, const std::vector<ObjectId>& clips, const std::vector<std::pair<ObjectId, int>>& redirected = {});
// Checkpoint 49: a Clips Session take is waiting to be written (its writing and its move into the slot
// are then one undo step).
bool audioTakePending(const App& a);
// K-94: the track a take was recorded for was deleted meanwhile: says which new one it is on.
void notifyTakeOnNewTrack(App& a, int track);
// N47-10: a track records when armed: an audio track by its mixer track's arm, a MIDI track by its arm
// button (this session) or by being the selected track (as the reference arms it by itself).
bool trackArmed(const App& a, int track);
bool midiArmedByHand(int track);
void toggleMidiArm(App& a, int track, bool exclusive);

}  // namespace gl::livelook
