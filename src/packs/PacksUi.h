// Gridline — plugin packs: editor entry points (see Packs.h).
#pragma once
#include "../app/PluginUI.h"

namespace gl::packs {

// Draws the custom editor for a pack type; false when no pack owns it.
bool drawEditor(App& a, const PluginTarget& t, float width);
// K-484: the custom editor of any built-in or pack type (the built-in editors of src/app first,
// then the packs'); false when none owns it.
bool drawPluginEditor(App& a, const PluginTarget& t, float width);
// K-484: the dialogs a pack's editor opens that the workstation draws among its own (Loupe's Split
// stems, Patch Player's missing-samples dialog): a single-plugin file draws only these.
void drawPluginDialogs(App& a);
// K-484: preset files dropped on a pack plugin's window (Plasma: Serum / Vital / Plasma presets and
// folders), imported into the pack's preset folder and the first one loaded. False when nothing was
// imported (or the target's pack is not in this link unit).
bool importDroppedPresets(App& a, const PluginTarget& t, const std::vector<std::string>& paths);
// 0.7.8: Seltmann's tab in Smooth's lower pane (the channel being edited, else the last or first one).
void seltmannPane(App& a);
// K-347: the Tracker's Chop page (Seltmann on one page beside the Tracker's other pages).
void seltmannChopPage(App& a);
// Per frame, after the plugin windows: windows a pack keeps open on its own
// (e.g. the audio editor's standalone window) and background work (recording).
void drawWindows(App& a);
// K-15: true when a pack shows this effect's editor in a panel of the main layout (Loupe
// pinned): the effect window is not drawn (and App::fxEditor is cleared).
bool claimEffectEditor(App& a, const PluginTarget& t);
// K-112 (R3): true when Loupe is pinned into the layout and `t` is a Loupe effect: the panel's
// session becomes that slot's, so a host that draws the panel's body shows this effect.
bool showInLoupePanel(App& a, const PluginTarget& t);
// K-112 (R3): the Loupe panel's content in w x h (a layout part's frame hosts it).
void drawLoupeBody(App& a, float w, float h);
// K-421: Loupe freely-resizable window sizing and size/scale menu (persisted in Settings).
void loupePreferredWindowSize(App& a, float extraW, float extraH, float workW, float workH, float& outW, float& outH, bool& forceApply);
void rememberLoupeWindowSize(App& a, float w, float h);
void drawLoupeSizeMenu(App& a);
// Dev checks (--dev-input): commands a pack answers ("loupe ..."); true when handled.
bool devCommand(App& a, const std::string& cmd, const std::vector<std::string>& args);
// Opens the audio editor (gl.edison) on a channel's sample in its own window.
// K-419: when `clip` is a Playlist audio clip id, its warp markers are imported into
// Loupe as editable markers and kept in sync when edited or sent back to the playlist.
bool openAudioEditor(App& a, const std::string& path, ObjectId channel, ObjectId clip = kNoId);
// The audio editor's windows of their own close (the panel pinned into the layout stays).
void closeAudioEditorWindows(App& a);
// Opens an audio file on its own in the audio editor (the browser's "Edit in Loupe"): the
// file itself is never changed; edits stay in the editor to drag out, send or save.
bool openFileInLoupe(App& a, const std::string& path);
// Record into the audio editor (J-8 record filter): arms the gl.edison slot of
// a mixer track to record while the transport plays (one is inserted into the
// first free slot when the track has none). Returns the slot, -1 = no room.
int armAudioEditorRecording(App& a, ObjectId track);
// J-184: loads a picture file into a Pixel Tone (gl.pixeltone) target: decoded
// on a worker thread, applied on the UI thread as one undo step ("load
// picture"); a file that is not a picture leaves the state as it was and says
// why. False when the target is not a Pixel Tone.
bool loadPicture(App& a, const PluginTarget& t, const std::string& path);
// K-408: loads an audio file into a pack-owned audio-loading plugin through its exact native load
// path (preserving auto-chop, deck selection, wavetable/IR import, undo and collab). `subTarget`
// selects a deck/osc/slot when relevant (e.g. Platter 0=Deck A / 1=Deck B).
bool loadAudioIntoPlugin(App& a, const PluginTarget& t, const std::string& path, const std::string& title = "", int subTarget = 0);
// J-150: true when a pack takes this device's MIDI for itself (a DJ deck bound to
// the controller, or learning a control): the app's links and templates skip it.
bool claimMidi(App& a, const std::string& device);
// J-175: true when a pack records while the record button is armed and the transport rolls
// (a deck setup armed with a track on a deck: its performance passes). Song mode without a
// time selection then plays on past the song end, as for audio recording.
bool recordsWithTransport(App& a);

}  // namespace gl::packs

#define GL_DECLARE_PACK_UI(P)                                       \
  namespace gl::packs::P {                                          \
  bool drawEditor(App& a, const PluginTarget& t, float width);      \
  }
