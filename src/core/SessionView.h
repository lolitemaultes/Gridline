// Gridline - K-472 V3: the live copy's view sidecar (<recovery>/<sid>.session.json). Written in the same pass as
// the live copy (and by the fork rescue from the same memory copy), read when "Recover project" opens that copy:
// the layout and its open windows, what is selected, where the editors are scrolled and zoomed, the Tracker page
// and cursor, the transport, and the edit list (labels, times, undo position). No project content beyond names,
// so it stays small. Pure data: app/SessionViewUi.cpp captures it from the app and applies it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace gl::sessionview {

struct Step {
  std::string label;
  int64_t time = 0;  // UTC seconds (UndoStack::timestampAt)
};

// K-472 V3: a hosted plugin whose stored state is older than its last change (the recovery names it).
struct Stale {
  std::string name;
  int64_t since = 0;  // UTC seconds
};

struct SessionView {
  int format = 1;
  int64_t written = 0;        // UTC seconds of this sidecar (the copy it goes with)
  std::string layout;         // layout::id of the layout shown
  std::vector<std::string> windows;  // the windows open (layoutui::windowFlags names)
  uint32_t curPattern = 0, selChannel = 0, selMixer = 0;
  std::vector<uint32_t> selChannels, clips;  // selected channels; the playlist's selected clips
  // Playlist and piano roll: scroll and zoom; the piano roll's pattern / channel and selected notes.
  double plPxPerTick = 0, plTrackHeight = 0, plScrollX = 0, plScrollY = 0;
  int64_t plSelStart = 0, plSelEnd = 0;
  double prPxPerTick = 0, prRowHeight = 0, prScrollX = 0, prScrollY = 0;
  uint32_t prPattern = 0, prChannel = 0;
  std::vector<int> prNotes;
  std::string trackerPage;  // the Tracker's page shown (empty: none)
  int trackerTrack = 0, trackerRow = 0;
  int playMode = 0;  // engine PlayMode
  double position = 0;
  bool looping = false;
  double loopStart = 0, loopEnd = 0;
  std::vector<Step> steps;  // the edit list, oldest first
  int undoPos = 0;          // UndoStack::position()
  std::vector<Stale> stalePlugins;
};

std::string toJson(const SessionView& v);
// False when the text is not a sidecar of a format this build reads (the view then stays as the project opens).
bool fromJson(const std::string& text, SessionView& v);
// <recovery dir>/<sid>.session.json
std::string sidecarPath(const std::string& recoveryDir, const std::string& sid);
// K-472 V3 (3.3): the fork rescue's rule for the sidecar: written to a temp file, read back, then renamed over.
bool writeChecked(const std::string& path, const SessionView& v);

// K-472 V3 (V9 fix): which of the crashed session's steps a version kept in that session covers ("Restore this
// point"). A version counts when it was kept between the first step and the crash, and its undo position names a
// step of the list; a later one wins. `crashedAt` is when the session crashed (0 unknown: the sidecar's own time):
// a version kept after the last copy, with no edit after it, still covers its step. Ids per step ("" none).
struct KeptVersion {
  std::string id;
  int64_t time = 0;     // UTC seconds
  int64_t undoPos = -1;
};
std::vector<std::string> coveredSteps(const std::vector<Step>& steps, int64_t written, int64_t crashedAt,
                                      const std::vector<KeptVersion>& keptOldestFirst);

}  // namespace gl::sessionview
