// Gridline - K-472 V7: the recording spill in the app (core/RecordSpill.h does the writing). While audio records,
// every take streams into <versions store>/recording/<session id>/ about once a second; a crash then keeps the takes
// up to the last spill, and the recovered project's banner offers "Recover recording", which places them where they
// were recorded (track, start, take lanes as Stop would), as one undo step.
#pragma once
#include <string>
#include <vector>

namespace gl {
class App;
}

namespace gl::recspillui {

// The recording session starts (AudioRecordUi): its spill folder, pointer and worker.
void begin(App& a);
// Each frame while the session is open: the takes' new frames to the worker (each frame: small copies), one spill a
// second; a spill that stopped (a full disk, a quota, a failed write) says so once on a card. The recording goes on.
void update(App& a);
// The session ended. `committed`: the takes' files in the project's recording folder (synced here first); the spill
// is removed then. `keep`: the commit failed, the spill stays for a recovery.
void end(App& a, const std::vector<std::string>& committed, bool keep);
// A recording is spilling (its session's copy is kept as unsaved work meanwhile).
bool active();
// Whole spills written in this recording (GRIDLINE_CRASH_TEST_FORCE=<kind>@spill:<n> crashes after the n-th).
long long spills();
// Recover recording: the takes in `dir`, read off the interface thread, then placed (one undo step "Recover recording").
void recover(App& a, const std::string& dir);
// Each frame: a recovery read that finished is placed.
void frame(App& a);
// The project was written to its file (App's save): recovered takes it holds have served, their spill goes.
void projectSaved(App& a);

// V7 follow-up: recordings kept after a session that did not end them (a crash, a failed commit), until recovered and
// saved, discarded or 30 days old (crash::pendingSpills). Read at the start and after each change here.
void refreshPending(App& a);
int pendingCount();
// Record menu (Tracker: Options > Recording and metronome) and Options > Recording: Recover recording (N takes) and
// Discard recording (N takes)... for each (nothing when there is none).
void menuItems(App& a);
// File > Versions: the same as a card above the versions (nothing when there is none).
void versionsCard(App& a, float width);
// Take names for a sentence: ("a", "b", "c"), or over three the first two and "and N more".
std::string takeList(const std::vector<std::string>& names);
// --dev-input "recspill pending | recover <n> | discard <n> | confirm" (n: 0 = oldest).
void devCommand(App& a, const std::vector<std::string>& args);

}  // namespace gl::recspillui
