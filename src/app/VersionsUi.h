// Gridline: K-472 V2, versions in the app. Wires the versions store (core/Versions.h) and its worker
// (core/VersionKeeper.h) to the open project: which store the project's versions go to, when they
// are written (every few minutes while it changes, before risky edits, on save, before a restore,
// after a crash recovery, the format upgrade of an older file), the failure card, and restoring.
// The UI is Settings > Versions and recovery and File > Revert to last version (the full history
// window is slice V4).
#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "../core/Json.h"
#include "../core/VersionRows.h"
#include "../core/Versions.h"

struct ImDrawList;
struct ImVec2;
namespace gl {
class App;
struct Song;
}

namespace gl::versionsui {

// The worker, made with the app (after its settings are loaded); shutdown writes what was posted.
void startup(App& a);
void shutdown(App& a);
// Per frame: the project's store, timed versions, the one failure card.
void frame(App& a);
// Before an edit that replaces much of the project (restoring anything, newly scanned plugins
// replacing the song, ...): a version of the unsaved work, at most one per 30 seconds.
void beforeRisky(App& a, const std::string& label);
// A save of the project is about to write over `path` (a Gridline project file): when that file is
// in an older format than the one now written, the file as it is becomes a pinned version (90 days).
void beforeSave(App& a, const std::string& path);
// K-471 P2: the state a background save (autosave) took when it began: its version is of that state.
struct SavedState {
  std::shared_ptr<const Song> song;
  uint64_t revision = 0;
  int64_t undoPos = 0;
  std::string label;
};
SavedState savedState(App& a, std::shared_ptr<const Song> song);
// The project was saved (`autosave`: by the autosave timer): a copy of what was saved (`as`: the
// state a background save wrote, else the project as it is).
void saved(App& a, bool autosave, const SavedState* as = nullptr);
// K-472 V5: the shared project right before this computer leaves it or ends the sharing (or makes it a normal
// project): a version of what is open, in the shared project's store.
void beforeLeave(App& a);
// K-472 V5: the project kept on this computer after leaving (or ending the sharing): it goes on with the shared
// project's versions (it takes that store's id; written into its file at its next save).
void keptAfterLeave(App& a);
// The project the crash recovery just opened: a version of the state found.
void recovered(App& a);
// The crash recovery copy (CrashUi): the song as it is now, written to `path` on the worker, then
// `done(ok)` there. False (nothing posted) while the previous copy is still being written.
bool postLive(App& a, const std::string& path, std::function<void(bool ok)> done);
bool liveBusy();
// K-472 V7: the open project's versions store ("" while versions are off); a recording spills into its recording/.
std::string storeDir(App& a);
// Waits at most `ms` for everything posted to the versions worker.
void drain(int ms);
// The id written into the project file at its next save (the store's key).
std::string projectUid(App& a);

// The versions of the open project, oldest first.
std::vector<versions::Version> list(App& a);
// Restoring for everyone in a shared project is for its admin only (false + why otherwise).
bool mayRestore(App& a, std::string* why = nullptr);
// Replaces the project with version `id` as one undoable step; a version of the current state is
// kept first (unless !keepCurrent: an assistant's proposal, measured and undone).
bool restore(App& a, const std::string& id, std::string* err = nullptr, bool keepCurrent = true);
// Opens version `id` as a separate, unsaved project (after asking to save the open one).
void openAsNew(App& a, const std::string& id);
// File > Revert to last version: the newest version that differs from what is open, else the
// newest backup written before versions existed. Again with nothing changed since: one further back.
bool revertToLast(App& a);
// The versions as the assistant tools list them (newest first).
Json listJson(App& a);

// K-472 V4: the History window's Versions section (rows newest first: icon, time, last edit, what differs
// from now, size, keep toggle; the picked row's Preview / Restore / Show in folder / Delete). `all`: every
// version (the Versions chip), else the newest few with a link to the rest.
void historySection(App& a, float width, bool all);
// Where this session's versions sit on the History window's scrubber (by undo position).
std::vector<versions::Mark> scrubberMarks(App& a);
// The scrubber's hover text for version `id` (time, reason, last edit).
std::string markText(App& a, const std::string& id);

// K-472 V4: the versions as other views list them (the Tracker's Files screen), newest first, and their actions (the
// same as the History window's: Restore asks first in a shared project, Delete asks first and never takes the newest).
struct RowView {
  std::string id, when, why, label, size, diff;  // diff: what differs from now ("" until worked out)
  versions::RowIcon icon = versions::RowIcon::Clock;
  bool kept = false, good = true, newest = false, byHand = false;  // byHand: kept by hand (its reason)
};
std::vector<RowView> rows(App& a);
std::string storeFolder(App& a);  // where the project's versions are kept ("" before the first)
void requestRestore(App& a, const std::string& id);
void requestDelete(App& a, const std::string& id);
void setKept(App& a, const std::string& id, bool kept);
// K-483: a version of the project as it is now, kept until the user lets it go (an assistant's keep_version). Its id, or "" and why.
std::string keepNow(App& a, const std::string& label, std::string& err);
void showFolder(App& a);

// K-472 V4: the protection glyph, a shield centred at `c` (`size` px; theme roles): dim while the work is protected
// (its tooltip: when the last version and the recovery copy were written), hot when the last write failed (the reason;
// a click opens Settings > Versions and recovery), hidden while the project is untouched; otherwise a click opens the
// History window on Versions. Returns false when hidden (nothing drawn).
bool guardGlyph(App& a, ImDrawList* dl, ImVec2 c, float size);

// --dev-input "versions keep|post|list|restore <n>|open <n>|wait|rows|pick <n>|pin <n>|delete <n>|window|guard" (tests).
void devCommand(App& a, const std::vector<std::string>& args);
// Settings > Versions and recovery.
void settingsPage(App& a, float fieldW);
// The settings folder's versions folder.
std::string root(App& a);

}  // namespace gl::versionsui
