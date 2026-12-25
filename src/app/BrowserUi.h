// Gridline — browser content in the app (J-16): the shared content index,
// drag & drop of browser files onto windows, double-click actions, sample
// preview with tempo sync, the plugin picker overlay and plugin thumbnails.
//
// Drag payloads: audio files travel as "GL_FILE" (path; every older sample
// target accepts it), other browser files (MIDI, presets, chains, projects,
// FL presets) as "GL_ITEM" (path). Plugins keep "GL_PLUGIN" (type).
#pragma once
#include <string>
#include <vector>
#include "../../third_party/imgui/imgui.h"
#include "../core/BrowserIndex.h"
#include "../core/ExternalDrop.h"
#include "../core/PreviewSource.h"
#include "../core/Types.h"
#include "../engine/AudioEngine.h"

namespace gl {

class App;
struct PluginTarget;

namespace browserui {

// The playlist picker's drag of a clip source ("GL_CLIPSRC": ClipKind, id).
// J-110: an audio clip source (a recorded take, a render, an edited or
// Seltmann loop in the picker) dropped on a plugin window or a channel row
// loads its file there like a browser audio file.
struct ClipSrcPayload {
  int kind;
  ObjectId id;
};

// Audio clips carried from the arrangement onto the channel rack ("GL_AUDIOCLIP": the count; the
// clips themselves are held here). A clip moved with the pointer out of the playlist onto the rack
// stops moving (it stays where it was) and becomes this drag: dropped on the rack it makes a Sampler
// channel with the clip's sound (the part of the file it plays, its reverse, pitch and stretch), or
// gives a sample channel's row the clip's part of the file. One undo step.
inline constexpr const char* kAudioClipPayload = "GL_AUDIOCLIP";
void carryClips(App& a, const std::vector<ObjectId>& clips);
// Per frame (the rack calls it, shown or not): keeps the carried drag alive while the button is held.
void carryFrame(App& a);
const std::vector<ObjectId>& carriedClips();
// The channel rack's window as drawn this frame (its rows and the space below them), for a clip
// moved there from the playlist: true when `m` is over it and the rack is the window under the pointer.
void noteRackArea(ImVec2 min, ImVec2 max, const void* rootWindow);
bool overRackArea(ImVec2 m);

// ---- content index ----
browse::Index& index();
// Loads the cache and starts indexing once (no-op in thumbnail mode).
void ensureIndex(App& a);
// K-478: the key, chord and tempo at the playhead, which a search with fits: scores against.
void fitToSong(App& a);
// Walks the roots again (new / changed / removed files).
void refreshIndex(App& a);
// Per frame: re-walks the roots every few minutes while idle (file watching).
void tickIndex(App& a);
// GitHub #66: the roots the index walks (Gridline's own content folders and the folders the user
// added; never another program's content unless added) and its pace (background, throttled).
std::vector<std::pair<std::string, bool>> indexRoots(App& a);
browse::Index::Pace indexPace();
// K-478 B5/B6: whether and where the index listens to the sounds it lists. Never on the battery; the switch is in the
// settings, the folders kept out of it (with all below them) in <config>/browser-quiet.txt.
void setListening(App& a, bool on);
bool listensTo(App& a, const std::string& folder);
void setListensTo(App& a, const std::string& folder, bool on);
void quietFolderMoved(App& a, const std::string& from, const std::string& to);
// The Listen to this folder item of a folder's menu: only where the index listens at all.
void listenMenuItem(App& a, const std::string& folder);
// Settings > Files: how far the library is, the switch and Rebuild.
void librarySettings(App& a);
std::string libraryText(const browse::Index::Status& st);  // its first line: how many sounds, and what the rest waits for
// Per frame (the main loop, browser shown or not): holds the indexing while the song plays or a
// mouse button is down.
void holdIndexWhileBusy(App& a);
// Stops the indexing worker (main, before teardown). J-46: on a first run the
// worker is still analysing the shipped packs when a short run quits; left to
// the index's static destructor it kept running while the function-local
// statics it uses (tag vocabulary, sample cache …), built after the index,
// were already destroyed.
void shutdownIndex();
// FL Studio's shipped "Data" folder (read in place), or "".
std::string flDataDir();
// Gridline's own content folders under the config dir ("Recorded",
// "Rendered", "Sliced audio", "Clipboard files"); created on demand.
std::string contentDir(App& a, const char* name);

// ---- drag & drop ----
struct DropPlace {
  ObjectId channel = kNoId;   // Rack: channel row under the mouse (optional): its content is replaced (J-97)
  int insertAt = -1;          // Rack: between rows: new channels are inserted at this channel index (J-97)
  ObjectId mixer = kNoId;     // MixerTrack / MixerSlot
  int slot = -1;              // MixerSlot
  int track = 0;              // Playlist lane
  Tick tick = 0;              // Playlist position
  ObjectId owner = kNoId;     // PluginWindow: channel (pluginSlot < 0) or mixer track
  int pluginSlot = -1;
  // K-112c (round 43): Playlist drops on the Clips layout's clip grid. `slotTicks` is one scene's
  // length: several clips go down the column at `track`, one per slot from `tick` (a scene's
  // start), and the live area grows to hold them. With `newTracks` (the grid's free column) each
  // clip makes its own track instead, side by side from `track`.
  Tick slotTicks = 0;
  bool newTracks = false;
  // Rack: new sampler channels go after the last channel (the free space below the rows), not after
  // the selected one; `group`: the display group the rack shows (>= 0): new channels join it.
  bool append = false;
  int group = -1;
  // 0.8.0: audio dropped on a Scribe with note edits (its window, or its channel row's Replace zone) whose
  // "New Scribe" side is under the pointer: a new Scribe channel below it plays the file, it stays as it is.
  bool newScribe = false;
};
// Call right after a browser item: makes it draggable.
void fileDragSource(const std::string& path, const char* label = nullptr);
// K-445: the system file manager at `path` (a folder; a file: the folder holding it, made when it
// is one of Gridline's folders not filled yet). "Show in Finder" / "Show in Explorer" / "Show in
// Files" (revealText, untranslated: pass it through i18n::tr). Hidden runs (tests) only print
// "reveal: <folder>". False (and a notice saying where the folder is) when nothing could open it.
const char* revealText();
bool revealInFileManager(App& a, const std::string& path);
// K-445: a file made by a plugin (a loop, a render, notes) placed without dragging it: as a clip
// on the playlist (a new lane below the used ones, or a new audio track in the Tracks layout, at
// the playhead's bar), or as a new channel in the channel rack. True when placed; a notice says
// where. The same planner as a drop, so it never depends on the window system's drag and drop.
bool addFileToPlaylist(App& a, const std::string& path);
bool addFileToRack(App& a, const std::string& path);
// Their menu items in the layout's own words (Studio: the playlist and the channel rack; Clips: the
// arrangement; the Tracks layout: its tracks; the Tracker: the song and the steps), translated.
const char* playlistAddText(const App& a);
const char* rackAddText(const App& a);
// What dropping `path` on `target` would do (FL presets are decoded, cached).
browse::DropAction dropActionFor(App& a, const std::string& path, browse::DropTarget target, const DropPlace& place);
// Between BeginDragDropTarget / EndDragDropTarget: accepts browser files for
// `target` (only those with an action there; shows the action while hovering).
bool acceptFileDrop(App& a, browse::DropTarget target, const DropPlace& place);
// J-97: the same with feedback for targets that draw their own highlight
// (the channel rack's rows): `hovering` is set while the drag hovers and would
// be taken; with `highlight` false the default target outline is left out.
struct DropFeedback {
  bool highlight = true;
  bool hovering = false;
  // R13-10: where the drop's tooltip stands (pivot: its anchor), instead of under the pointer.
  bool tipAt = false;
  float tipX = 0, tipY = 0, tipPivotX = 0, tipPivotY = 0;
};
bool acceptFileDrop(App& a, browse::DropTarget target, const DropPlace& place, DropFeedback* fb);
bool dropFiles(App& a, const std::vector<std::string>& paths, browse::DropTarget target, const DropPlace& place);
// J-97: plugins dragged from the browser / plugin picker ("GL_PLUGIN"):
//   Rack: a channel row -> its instrument is replaced (routing, volume, pan,
//         steps and notes stay; FL "Replace"); between rows -> a new channel
//         there; the free area -> a new channel (as before);
//   Playlist -> a new channel; MixerTrack -> the first free effect slot;
//   MixerSlot -> that slot; PluginWindow -> replaces the shown instrument /
//   effect of the same kind. Instruments only go where instruments live and
//   effects where effects live; elsewhere the drag is refused with a reason.
// Between BeginDragDropTarget / EndDragDropTarget. One undo step.
bool acceptPluginDrop(App& a, browse::DropTarget target, const DropPlace& place, DropFeedback* fb = nullptr);
// What dropping plugin `type` there does ("" = refused, `why` says why).
std::string pluginDropLabel(App& a, const std::string& type, browse::DropTarget target, const DropPlace& place, std::string* why = nullptr);
bool performPluginDrop(App& a, const std::string& type, browse::DropTarget target, const DropPlace& place);
// J-97: loads an audio file into a channel's sample (one undo step). The
// channel keeps its routing, volume, pan, steps and notes; it is renamed after
// the file only when its name was automatic (the instrument's name or the old
// sample's). Other instruments become a sampler holding the file.
// `keepSampleInstrument`: every instrument that holds a sample keeps it (plugin
// windows: Tercet's custom wave too); otherwise only the sample players do.
bool loadChannelSample(App& a, ObjectId channel, const std::string& path, const char* label = "replace sample", bool keepSampleInstrument = false);
// Plugin window drop zone (whole window): presets of the same plugin, samples
// for sample-based plugins. Call from the window header.
void pluginWindowDropTarget(App& a, const PluginTarget& t);
// J-160: the audio file a drag carries, for editors with sample slots of their own
// (Platter's decks): a browser or desktop file (the first ready audio file of
// several), a playlist clip source, a channel rack row that holds a sample. ""
// when it carries none (`why`, when given: a reason to show, e.g. a recording that
// is still being written).
std::string draggedAudioFile(App& a, const ImGuiPayload* pl, std::string* why = nullptr);
// Runs the action. Returns false (with a notification) when nothing happened.
bool performDrop(App& a, const std::string& path, browse::DropTarget target, const DropPlace& place);
// Double-click in the browser / file dropped onto the app window.
void openFile(App& a, const std::string& path);

// ---- several files at once (J-75: drags from other applications) ----
// Payload "GL_FILES": the items of the external drag (ExternalDragUi.h);
// one file that is already on disk travels as "GL_FILE" / "GL_ITEM" like a
// browser file, so every sample slot takes it too.
// What an item is (presets decoded, folders, pending items by name).
browse::DropItem dropItemFor(const xdrop::Item& it);
// Modifier keys as ImGui sees them (external drags feed theirs in).
xdrop::Mods currentMods();
// What dropping `items` on `target` at `place` does, with the hint text.
xdrop::Plan planFor(App& a, const std::vector<xdrop::Item>& items, browse::DropTarget target, const DropPlace& place, const xdrop::Mods& mods);
// Runs it as one undo step (clips stacked / one after another, unsupported
// files notified). Pending items: the drop waits until their files are here.
bool performItems(App& a, const std::vector<xdrop::Item>& items, browse::DropTarget target, const DropPlace& place, const xdrop::Mods& mods);
// Files dropped where no window takes them (each opened like a double click).
void openFiles(App& a, const std::vector<xdrop::Item>& items);
// The drop hovering `target` this frame (accepted), for drop previews such as
// the playlist's ghost clips; nullptr otherwise.
struct HoverPlan {
  browse::DropTarget target = browse::DropTarget::Workspace;
  xdrop::Plan plan;
  std::vector<xdrop::Item> items;
};
const HoverPlan* hoverPlan(browse::DropTarget target);
// Adds a folder to the browser's user folders (and indexes it).
void addBrowserFolder(App& a, const std::string& dir);
// K-112b: the plugin database as a list of its own (the Logic layout's Library): favourites,
// instruments, audio and note effects by category, installed plugins; `filter` lists the matches.
// Draw it inside a child window (its rows are the browser's: drag, double-click, star, menu).
void drawLibrary(App& a, const std::string& filter);
// K-112b: the Library's sounds (factory presets of the built-in instruments, by kind of sound).
void drawSounds(App& a, const std::string& filter);
// Browser window drop zone (folders); call inside the browser window.
void browserDropTarget(App& a);

// ---- preview ----
// Plays a sample; with tempo sync on and a known loop tempo it stretches and phase-locks to the transport.
void previewFile(App& a, const std::string& path, double startNorm = -1.0);
// K-612: how the player (PreviewPlayer.h) sounds a file that is decoded, with the options below, and the song's own sound, made by
// previewSong + renderPreview (engine/PreviewRender.h).
void previewDecoded(App& a, const std::string& path, SamplePtr s, const PreviewInfo& info, double startNorm, bool exact);
void previewRendered(App& a, const std::string& path, SamplePtr s, const PreviewInfo& info, const Song& one, double startNorm, bool exact);
void previewInstrument(const std::string& path, uint64_t ask, const std::string& from);  // a note of it, made on a worker
// What a sound says about its beat: its tempo (0: not known), whether it repeats (a loop), and the quarter notes its file states.
struct SoundTempo {
  double bpm = 0, beats = 0;
  bool repeats = false;
  bool follows = false;  // with Sync on it keeps the song's time
};
SoundTempo soundTempo(const std::string& path, double seconds);
// K-416: jumps preview playhead to normalized position [0, 1) (starts previewing if not active).
void scrubPreview(App& a, const std::string& path, double normPos);
// K-407 / K-417: preview controls (Sync, Start on quant, Speed, Pitch, Carry pitch on drop). K-554: all but the pitch are
// remembered in the settings (keepPreviewChoices, called by the Browser each frame, writes a changed one).
bool& previewSync();
int& previewQuant();          // 0=1/8, 1=1/4, 2=1/2, 3=1 bar (matches AudioEngine::PreviewQuant)
int& previewSpeedIdx();       // 0=x1/2, 1=x1, 2=x2
double previewSpeedMult();    // 0.5, 1.0, or 2.0
float& previewPitchSt();      // semitones (-12..+12), remembered per session
bool& previewCarryPitch();    // carry pitch setting when dragging into project
const std::string& previewActivePath(App& a);  // the file the preview player plays now (K-612), whoever started it
void keepPreviewChoices(App& a);
// K-554: what Start on does for a file now: it waits for the song's next step, or why the preview starts at once.
enum class PreviewStart { Waits, SyncOff, NoTempo, Stopped };
PreviewStart previewStart(App& a, const std::string& path);
void syncPreviewControls(App& a);  // push live pitch/speed/quant updates to AudioEngine

// ---- for the preview's panel (PreviewPanel.h) ----
bool menuOpen(const char* id);         // a pop-up in the Browser's menu style; menuClose() when it returns true
void menuClose();
void menuHeading(const char* english);
// A file's right-click menu, as rows of an open menu; `s`: the sound of the song it was opened for (its Preview plays that).
void fileMenuItems(App& a, const std::string& path, const preview::Source& s = {});
void showFile(App& a, const std::string& path);  // the file in the Browser's list
bool starred(const std::string& path);
void flipStar(const std::string& path);
const char* starTag();
std::string secondsText(double s);
void kitPads(App& a, ImDrawList* dl, ImVec2 p0, ImVec2 p1, const std::string& kit);
void kitFacts(const std::string& kit, std::string& name, std::vector<std::string>& facts);

// ---- plugin picker (F8) ----
void drawPluginPicker(App& a);
// (dev "pickerhead") the header parts drawn last frame, their overlaps and parts outside it.
std::string devPickerHeader();
// K-93: every plugin the picker lists (no filter or search); pickerAdd() adds one.
std::vector<const PluginInfo*> pickerPlugins(App& a);
void togglePluginPicker();
// K-125: what a pick in the plugin picker does with `type` (an instrument: a new channel whose
// editor opens). False for unknown types.
bool pickerAdd(App& a, const std::string& type);
// Shows the browser on its current-project tab (View > Project picker).
void showProjectTab(App& a);
// K-17 / K-18 dev checks: "--dev-input" lines "browser ..." (Browser.cpp lists them).
bool devCommand(App& a, const std::vector<std::string>& args, int frame);
bool pluginPickerOpen();

// ---- in-house glyphs ----
void drawStar(ImDrawList* dl, ImVec2 center, float radius, ImU32 col, bool filled);
// Category glyph for a plugin (synth wave, drum pads, delay taps, filter
// curve, …), drawn as vectors in a size x size box centred on `center`.
void drawCategoryGlyph(ImDrawList* dl, const std::string& category, int pluginKind, ImVec2 center, float size, ImU32 col);
// Category glyph colour role (tile / icon tint).
uint32_t categoryRole(const std::string& category, int pluginKind);

// ---- thumbnails (<config>/thumbs/<type>.png) ----
// Texture of a built-in plugin's editor thumbnail (loaded lazily); 0 when none.
ImTextureID pluginThumb(App& a, const std::string& type, ImVec2* size);
std::string thumbPath(App& a, const std::string& type);
// Starts a child process that renders every editor once (--make-thumbs).
void startThumbnailRun(App& a);
bool thumbnailRunActive();
// --make-thumbs mode (main.cpp): draw the editor window, then capture it.
void beginThumbMode(App& a, const std::string& onlyType = "");
bool thumbMode();
// Q-7 --layout-audit <dir>: every built-in editor at widths x1 / x1.5 / x2;
// controls closer than inset::kMinInset to their panel's edge go to
// <dir>/layout_audit.tsv, editors (width x1, issues outlined) to <dir>/sheet_NN.png.
void beginAuditMode(App& a, const std::string& dir);
// GSF G5 (b): the audit's still clock (--fixed-dt) also packs the glyph atlas the same way every run: before each
// editor's frames the atlas is cleared, and before its captured frames it is rebuilt from the glyphs those frames use
// (printable ASCII and every glyph drawn, per font and size, in sorted order), so a picture never depends on the order
// glyphs were first drawn in (live values, load). Call auditAtlasBeforeFrame() between frames, before ImGui::NewFrame().
void setAuditStillAtlas(bool on);
void auditAtlasBeforeFrame();
// J-92: with --layout-audit, also click every item of each editor (pages, tabs) for the binding audit.
void setBindingCrawl(bool on);
// K-457 --light-audit: the layout audit's run in Light, every editor and every state its crawl
// reaches checked for dark regions (light_audit.tsv, light_fail/); allowlist: type<TAB>reason.
void setLightAudit(const std::string& allowlist);
// Issues the finished audit found (main's exit status in audit mode).
int auditIssueCount();
void thumbDraw(App& a);
// After rendering: reads the editor from the framebuffer. False when done.
bool thumbCapture(App& a, int fbW, int fbH);
// K-490: the main loop reports each frame it rasterized (the light audit counts them).
void thumbNoteDrawn();
// K-490: true on a frame of the light audit whose pixels nobody reads (it is laid out, not drawn).
bool thumbSkipDraw();

}  // namespace browserui
}  // namespace gl
