// Gridline - J-111: collaboration in the app. The collaboration panel
// (members, invite, reconnect, leave), Join collaborative project, the sync
// review for the admin, collaborators in the top bar, remote cursors, flashes
// of remote edits, loading placeholders, the Collaboration settings page
// (profile, picture, colour, identity, connection, version status) and the
// version gate. Logic: src/collab (Controller, Session, Hub). Docs:
// docs/collaboration.md.
#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"

namespace gl {
class App;
struct PluginTarget;
namespace collab {
class Controller;
class Session;
}
}

namespace gl::collabui {

// Per frame before drawing (network, remote edits, gesture, presence, saving).
void frame(App& a, double now);
// Windows and dialogs (after the other windows).
void draw(App& a);
// Right after ImGui::NewFrame: what the pointers are over is collected while the
// windows draw (J-111d, CursorAnchor.h).
void beginFrame(App& a);
// This user's pointer anchor (sent to the others), and collaborators' cursors on
// top of everything (call last, after every window, popup and menu).
void drawCursors(App& a);
// K-106: edit cursors in a pattern, by shared ids and pattern ticks (any layout can show one).
// The tracker sets this user's every frame it has the cursor; collaborators' come from their
// presence: their edit cursor, or else their pointer over a piano roll grid (pattern, channel,
// tick). Selection: channels selChannel0..selChannel1 in rack order, ticks [selTick0, selTick1).
struct EditCursor {
  uint32_t pattern = 0, channel = 0;
  double tick = 0;
  uint32_t selChannel0 = 0, selChannel1 = 0;
  double selTick0 = 0, selTick1 = 0;
};
void setEditCursor(const EditCursor& c);
// K-84 phase 6: the Scribe note editor's selection (the clip or channel, comma-separated note ids),
// set every frame an editor is open; collaborators see the notes outlined in this user's colour.
void setScribeSelection(uint32_t object, const std::string& ids);
struct PeerScribe {
  uint32_t object = 0;
  std::vector<std::string> ids;
  uint32_t color = 0;  // 0xRRGGBB
  std::string name;
};
std::vector<PeerScribe> peerScribeSelections(App& a);
struct PeerEdit {
  EditCursor at;
  uint32_t color = 0;  // their colour (0xRRGGBB)
  std::string name;
  bool pointer = false;  // from their pointer (no edit cursor of their own)
};
std::vector<PeerEdit> peerEdits(App& a);
// K-102: collaborators whose pointer is over the song's chord lane (any layout): the song tick under
// it and their colour, so the chord there can show who is on it.
struct PeerLane {
  double tick = 0;
  uint32_t color = 0;  // 0xRRGGBB
  std::string name;
};
std::vector<PeerLane> peerLanePointers(App& a);
// Top bar: collaborator chips right to left from `rx`; returns the new right edge.
float topBar(App& a, ImDrawList* dl, float rx, float top, float height);
float topBarWidth(const App& a, float height);
// Settings > Collaboration.
void settingsPage(App& a, float fieldW);
// Project settings: the Collaboration section.
void projectSection(App& a);
// J-111f: "Shared name  <name>  Rename..." as a form row (Project info), labels ending at `labelX`;
// nothing when no collaborative project is open.
void projectNameRow(App& a, float labelX);
// J-111f: the open collaborative project's shared name ("" otherwise): the window title.
std::string projectTitle(const App& a);
// File menu entries.
void fileMenu(App& a);
// K-106: in the Tracker the Collaboration panel is a page of the header band (TrackerFrame.cpp swaps
// the band to it while a.showCollab is on), drawn in the band's look over [p0, p1): the pages at the
// left (Share, Projects or Session, Members, Invite; Profile, Connection), Exit at the foot. The
// panel's window is not drawn there (CollabUiTracker.inc).
void trackerPage(App& a, ImVec2 p0, ImVec2 p1);
// The page drew on this frame or the one before (the layout inventory: the panel is hosted there).
bool trackerPageShown();

// J-111e: how "Show in Finder / Files" opens a folder (main.cpp: SDL_OpenURL with a file:// URL).
void setOpenUrl(std::function<bool(const std::string&)> f);
// J-219: opens a URL (a file:// URL opens the file in its default app); false when it cannot.
bool openUrl(const std::string& url);
// The collaboration controller (made on first use; nullptr in plugin builds).
collab::Controller* controller(App& a);
collab::Session* session(App& a);
bool active(const App& a);
// K-142 (0.7.8 follow-up): files on their way to a collaborator (sent a share per frame: the idle
// frames keep their pace meanwhile).
bool sendingFiles(const App& a);
// Opening a project file: a collaborative project opens with its session (or
// asks for an update first). Returns true when it handled the file.
bool openIfCollab(App& a, const std::string& projectFile, bool* opened = nullptr);
// J-167: before a project load starts. NotCollab: an ordinary project; Blocked: a collaborative
// project that cannot open here (an update is needed, no display name yet; the reason is
// shown); Open: a collaborative project that openIfCollab will open.
enum class OpenGate { NotCollab, Blocked, Open };
OpenGate openGate(App& a, const std::string& projectFile);
// A collaborative project folder (or its .gridline-collab folder, or a file in
// it): its project file; "" otherwise. File > Open, drops and recent files
// open a collaborative project through this.
std::string projectFileIn(const std::string& path);
// Before the open project is replaced (new / open): the session closes.
void closeSession(App& a);
// Every plugin may be used (k078-collabplug: installed plugins are shared too; kept for the callers).
bool pluginAllowed(const App& a, const std::string& type);
// k078-collabplug: in a collaborative project, at the top of an installed plugin's pane: the plugin is
// not installed here (with its settings arriving), who lacks it, and who has the pointer in it.
void pluginStrip(App& a, const PluginTarget& t, float width);
// A missing plugin's pane may offer the same plugin in another format (not in a collaborative
// project: that would replace it for everyone).
bool pluginOffersOtherFormats(App& a);
// The file of a sample / IR is still arriving from a collaborator.
bool fileLoading(App& a, const std::string& path, float* progress = nullptr);
// A collaborator just changed `object` ("channels/#5", "playlist/#40", "mixer/#3"):
// 0..1 highlight strength and the collaborator's colour.
float flash(App& a, const std::string& object, ImU32* color = nullptr);
// K-86 part 2: trigger a brief highlight flash on `object` (colorRgb == 0 uses theme hot/accent).
void triggerFlash(App& a, const std::string& object, uint32_t colorRgb = 0, double durationSec = 1.8);
bool hasFlash(const App& a, const std::string& object = "");
uint32_t memberColorRgb(const App& a, uint64_t site);
// Striped "loading" overlay for a placeholder (clip or slot).
void drawLoading(ImDrawList* dl, ImVec2 a, ImVec2 b, float progress, bool compact);
// Opens the collaboration panel / join dialog.
void openPanel(App& a);
void openJoin(App& a);
// Scripted runs (--dev-input "<frame> collab <command> <args>", see main.cpp) and,
// per frame in such runs, their pending actions and waitfor signals.
// Returns true when the command moved this user's pointer to *pointer ("collab point").
bool devCommand(App& a, const std::vector<std::string>& args, int frame, ImVec2* pointer = nullptr);
void devFrame(App& a);
// Dev / screenshots (--show collab-demo): a collaborative session with a simulated
// collaborator in this process (in-memory network): their cursor, edits, an audio
// file still arriving, conflicting offline edits for the review.
void startDemo(App& a, const std::string& folder, bool quietReview = false);
// J-111g: the system pointer arrow's height in logical units (host/ui/NativeView.h
// pointerSize over the interface scale): collaborators' cursors are drawn this size.
void setPointerSize(float logicalH, const std::string& source);

// ---- J-146: the welcome screen's Collaborative view (LauncherCollab.cpp) ----
// A person's round picture (or initials on their colour); `online` 1 / 0 draws a presence dot, -1 none.
void drawPersonAvatar(App& a, ImDrawList* dl, ImVec2 c, float r, const std::string& name, uint32_t color, const std::string& jpeg, int online);
// What a project tile's menu does, with the panel's semantics and confirmations. Actions that
// need the project open (invite, reconnect code, leave, stop sharing) open it first.
// `state`: 0 active, 1 removed, 2 no longer shared, 3 folder missing (collab::ListProject::State).
enum class ProjectAction { Open, Invite, Reconnect, Leave, StopSharing, Locate, KeepCopy, Forget, Reveal, CopyPath };
void projectAction(App& a, ProjectAction act, const std::string& projectId, const std::string& folder, const std::string& name, int state);
// The Join window, with `code` filled in ("" = empty).
void joinWithCode(App& a, const std::string& code);
// A new empty project made collaborative (File > New collaborative project...).
void newCollaborative(App& a);
// The open project: back to it, the Collaboration panel's "Share this project" ready.
void shareOpenProject(App& a);
// Dev / screenshots (--show launcher-collab-demo): collaborative projects with simulated
// collaborators in this process (in-memory network) who answer presence probes for real.
void startLauncherDemo(App& a, const std::string& folder);

}  // namespace gl::collabui
