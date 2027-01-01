// Gridline - menu bar styles of the layout presets (K-79, core/MenuStyle.h):
// the menu definition (MenuDef.h) each block stands for. The studio blocks are
// the studio menus (Menus.cpp); the gathered blocks only call existing commands.
#include <algorithm>
#include <map>
#include <string>
#include "../../third_party/imgui/imgui.h"
#include "SessionRecord.h"
#include "../core/HeldFeatures.h"
#include "../core/I18n.h"
#include "../core/MenuOps.h"
#include "../core/MenuOpsExtra.h"
#include "../core/ProjectFiles.h"
#include "../core/MenuStyle.h"
#include "../core/MixerOps.h"
#include "../core/Meter.h"
#include "../core/TrackModes.h"
#include "../core/TrackModel.h"
#include "App.h"
#include "ContextMenus.h"
#include "LayoutParts.h"
#include "ExportUi.h"
#include "ClipGridView.h"
#include "TransportShared.h"
#include "UndoUi.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "LayoutShellUi.h"
#include "UpdateUi.h"
#include "MenuDef.h"
#include "imgui_hooks/ImGuiItemHook.h"
#include "MidiUi.h"
#include "RecordSpillUi.h"
#include "StageView.h"
#include "TrackerEditors.h"
#include "TrackerView.h"
#include "TrackMemo.h"
#include "Windows.h"
#include "AudioRecordUi.h"
#include "FreezeUi.h"
#include "../core/MenuParity.h"
#include "../engine/ClipOps.h"
#include "RenderSheetUi.h"
#include <set>

namespace gl {

namespace md = menudef;
using namespace menus;
using i18n::N_;

namespace {

const md::Menu& navigateDef() {
  static const md::Menu m = {
      md::item(N_("Go to the start"), "transport.toStart", [](App& a) { a.engine.setPosition(0); }),
      md::item(N_("Back one bar"), "transport.rewindBar",
               [](App& a) {
                 const Tick bar = std::max<Tick>(1, a.doc.song().barTicks());
                 const Tick pos = static_cast<Tick>(a.engine.position());
                 const bool songBars = a.engine.mode() != PlayMode::Pattern;  // K-193: real bars of the song's meter map (as the top bar)
                 a.engine.setPosition(std::max<Tick>(0, songBars ? MeterMap(a.doc.song()).barStartAt(std::max<Tick>(0, pos - 1)) : (pos - 1) / bar * bar));
               }),
      md::item(N_("Forward one bar"), "transport.forwardBar",
               [](App& a) {
                 const Tick bar = std::max<Tick>(1, a.doc.song().barTicks());
                 const Tick pos = static_cast<Tick>(a.engine.position());
                 const bool songBars = a.engine.mode() != PlayMode::Pattern;
                 a.engine.setPosition(songBars ? MeterMap(a.doc.song()).nextBar(pos) : (pos / bar + 1) * bar);
               }),
      md::submenu(N_("Markers"), {md::provider([](App& a) {  // K-112B: go to a marker (MAP.md 2.1 Go To)
                    const auto& ms = a.doc.song().markers;
                    int shown = 0;
                    for (size_t i = 0; i < ms.size(); ++i) {
                      if (ms[i].name.empty()) continue;
                      ImGui::PushID(static_cast<int>(i));
                      if (ImGui::MenuItem(ms[i].name.c_str())) a.engine.setPosition(ms[i].pos);
                      ImGui::PopID();
                      ++shown;
                    }
                    if (!shown) ImGui::MenuItem(i18n::tr("No markers"), nullptr, false, false);
                  })}),
      md::separator(),
      md::item(N_("Cycle"), "transport.cycle", [](App& a) { toggleCycle(a); })
          .check([](App& a) { return a.playlist.selEnd > a.playlist.selStart; }),
      md::item(N_("Add marker"), "playlist.marker", [](App& a) { tracksAddMarker(a); }),
      md::separator(),  // K-112b: grouped as MAP.md 2.1: go to, scroll, zoom, then our play modes
      md::item(N_("Follow the song position"), [](App& a) { a.settings.set("ui.autoScroll", !a.settings.getBool("ui.autoScroll")); })
          .check([](App& a) { return a.settings.getBool("ui.autoScroll"); }),
      md::separator(),
      md::submenu(N_("Zoom"), {md::item(N_("Zoom in"), "playlist.zoomIn", [](App& a) { a.playlist.zoomRequest *= 1.5f; }),
                               md::item(N_("Zoom out"), "playlist.zoomOut", [](App& a) { a.playlist.zoomRequest /= 1.5f; }),
                               md::item(N_("Zoom to fit the song"), "playlist.zoomFit", [](App& a) { a.playlist.fitRequest = true; })}),
      // N45-07 / N45-09: Studio's play modes.
      md::separator(),
      md::item(N_("Song mode"), "transport.songMode", [](App& a) { a.engine.setMode(PlayMode::Song); })
          .check([](App& a) { return a.engine.mode() == PlayMode::Song; }),
      md::item(N_("Pattern mode"), [](App& a) { a.engine.setMode(PlayMode::Pattern); }).check([](App& a) { return a.engine.mode() == PlayMode::Pattern; }),
      md::item(N_("Live mode"), [](App& a) { a.engine.setMode(a.engine.mode() == PlayMode::Live ? PlayMode::Song : PlayMode::Live); })
          .check([](App& a) { return a.engine.mode() == PlayMode::Live; }),
  };
  return m;
}

const md::Menu& recordDef() {
  static const md::Menu m = {
      md::item(N_("Record"), "transport.record", [](App& a) { a.recordArmed = !a.recordArmed; }).check([](App& a) { return a.recordArmed; }),
      md::separator(),
      md::toggle(N_("Metronome"), "options.metronome", [](App& a) { return &a.metronome; }),
      md::item(N_("Count-in"), "options.countIn", [](App& a) { a.countInBars = a.countInBars > 0 ? 0 : std::max(1, a.countInLength); }).check([](App& a) { return a.countInBars > 0; }),
      md::toggle(N_("Step record"), nullptr, [](App& a) { return &a.stepRecord; }),
      md::submenu(N_("Recording options"), {md::provider([](App& a) { recordOptionsMenu(a); })}),
      md::provider([](App& a) { recspillui::menuItems(a); }),  // K-472 V7 follow-up: Recover / Discard recording (N takes)
      md::separator(),
      md::toggle(N_("Typing keyboard to piano"), "options.typingKeyboard", [](App& a) { return &a.typingKeyboard; }),
      md::submenu(N_("Typing keyboard options"), {md::provider([](App& a) { typingKeyboardMenu(a); })}),
      md::toggle(N_("Multilink to controllers"), nullptr, [](App& a) { return &a.multilink; }),
  };
  return m;
}

// K-112b: the track the Track menu acts on: the first selected header, else the first selected
// clip's track, else the first track.
int currentTrack(App& a) {
  const Song& s = a.doc.song();
  if (!a.playlist.trackSel.empty()) return *a.playlist.trackSel.begin();
  for (ObjectId id : a.playlist.selected)
    if (const Clip* c = s.clip(id)) return c->track;
  return 0;
}

// K-106: the Tracker's pages and header screens, worded as the header's page strip and buttons
// word them (one name per command), each with the Tracker set's Ctrl+Alt key.
const md::Menu& pagesDef() {
  static const md::Menu m = {
      md::item(N_("Pattern"), "view.patternEditor", [](App& a) { trackerview::showPage(a, "Pattern editor"); }),
      md::item(N_("Song"), "view.playlist", [](App& a) { trackerview::showPage(a, "Playlist"); }),
      md::item(C_("tracker page", "Roll"), "view.pianoRoll", [](App& a) { trackerview::showPage(a, "Piano roll"); }),
      md::item(N_("Score"), "view.score", [](App& a) { trackerview::showPage(a, "Score"); }).only([](App&) { return held::score(); }),  // K-560
      md::item(N_("Steps"), "view.channelRack", [](App& a) { trackerview::showPage(a, "Channel rack"); }),
      md::item(N_("Mix"), "view.mixer", [](App& a) { stageui::setView(a, false), trackerview::showPage(a, "Mixer"); }),  // the strips, as its key
      md::item(N_("Mod"), "view.lfoBoard", [](App& a) { trackerview::showPage(a, "LFO board"); }),  // K-247
      md::item(N_("Pads"), "view.pads", [](App& a) { trackerview::showPage(a, "Live pads"); }),
      md::separator(),
      // (its window; the key opens the instrument's editor under the header here, so the row shows none)
      md::item(N_("Channel settings"), [](App& a) { a.settingsChannel = a.settingsChannel != kNoId ? kNoId : a.selChannel; })
          .check([](App& a) { return a.settingsChannel != kNoId; }),
      // TRK-1118: the selected instrument's own editor in a window (an installed plugin's window, a built-in's
      // editor floating), as the instrument list's menu and the Channel frame's button open it.
      md::item(N_("Open plugin window"), [](App& a) { trackereditors::openPluginWindow(a, a.selChannel); })
          .when([](App& a) { return a.doc.song().channel(a.selChannel) != nullptr; }),
      md::item(N_("Audio editor"), "view.audioEditor", [](App& a) { trackerview::toggleAudioPage(a); }).check([](App& a) { return trackerview::audioPageFront(a); }),
      md::item(N_("Files"), "view.files", [](App&) { trackerview::setHeaderSwap(trackerview::headerSwap() == 2 ? 0 : 2); })
          .check([](App&) { return trackerview::headerSwap() == 2; }),
      md::item(N_("Tracker help"), "help.trackerKeys", [](App&) { trackerview::setHeaderSwap(trackerview::headerSwap() == 1 ? 0 : 1); })
          .check([](App&) { return trackerview::headerSwap() == 1; }),
      md::separator(),
      md::item(N_("Header band"), "view.headerBand", [](App& a) { trackerview::setExtended(a, !trackerview::extended()); })
          .check([](App&) { return !trackerview::extended(); }),
      md::item(N_("Transpose box"), "view.transposeBox", [](App& a) { trackerview::toggleScopeTool(a, 1); })
          .check([](App&) { return trackerview::scopeTool() == 1; }),
      md::item(N_("Advanced edit"), "view.advancedEdit", [](App& a) { trackerview::toggleScopeTool(a, 3); })
          .check([](App&) { return trackerview::scopeTool() == 3; }),
      md::item(N_("Clean up box"), "view.cleanUp", [](App& a) { trackerview::toggleScopeTool(a, 2); })
          .check([](App&) { return trackerview::scopeTool() == 2; }),
      md::item(N_("MIDI box"), "view.midiBox", [](App& a) { trackerview::toggleScopeTool(a, 4); })
          .check([](App&) { return trackerview::scopeTool() == 4; }),
      md::item(N_("Sample tools box"), "view.sampleTools", [](App& a) { trackerview::toggleScopeTool(a, 5); })
          .check([](App&) { return trackerview::scopeTool() == 5; }),
  };
  return m;
}

// K-106: the Tracker's Edit menu. On the Pattern page the clipboard items act on the pattern's
// block (the classic block keys shown); on another page on what that page has selected, as
// Studio's Edit does. Then the row edits of the pattern editor.
bool onPattern(App&) { return trackerview::shown(); }
const char* editKeyOf(const App& a, const char* op) {
  const char* prefix = a.editFocus == App::EditFocus::Playlist ? "playlist." : a.editFocus == App::EditFocus::Rack ? "rack."
                       : a.editFocus == App::EditFocus::Mixer ? "mixer." : "piano.";
  return keys::label((std::string(prefix) + op).c_str());
}
const char* trackerKey(App& a, const char* tracker, const char* op) { return onPattern(a) ? tracker : editKeyOf(a, op); }
const md::Menu& trackerEditDef() {
  static const md::Menu m = {
      md::item(nullptr, "edit.undo", [](App& a) { undoui::undo(a); })  // (N49-06: waits while Clips records)
          .text([](App& a) {
            const auto& h = a.doc.history();
            return h.canUndo() ? "Undo " + h.undoLabel() : std::string("Undo");
          })
          .when([](App& a) { return a.doc.history().canUndo(); }),
      md::item(nullptr, "edit.redo", [](App& a) { a.doc.redo(); })
          .text([](App& a) {
            const auto& h = a.doc.history();
            return h.canRedo() ? "Redo " + h.redoLabel() : std::string("Redo");
          })
          .when([](App& a) { return a.doc.history().canRedo(); }),
      md::item(N_("Undo history"), "edit.history", [](App& a) { a.showHistory = !a.showHistory; }).check([](App& a) { return a.showHistory; }),
      md::separator(),
      md::item(C_("clipboard", "Cut"), [](App& a) { onPattern(a) ? trackerview::blockOp(a, trackerview::BlockOp::Cut) : editCut(a); })
          .keyText([](App& a) { return trackerKey(a, "Alt+F3", "cut"); }),
      md::item(N_("Copy"), [](App& a) { onPattern(a) ? trackerview::blockOp(a, trackerview::BlockOp::Copy) : editCopy(a); })
          .keyText([](App& a) { return trackerKey(a, "Alt+F4", "copy"); }),
      md::item(N_("Paste"), [](App& a) { onPattern(a) ? trackerview::blockOp(a, trackerview::BlockOp::Paste) : editPaste(a); })
          .keyText([](App& a) { return trackerKey(a, "Alt+F5", "paste"); })
          .when([](App& a) { return onPattern(a) ? trackerview::hasClip() : canPaste(a); }),
      md::item(N_("Delete"), [](App& a) { onPattern(a) ? trackerview::blockOp(a, trackerview::BlockOp::Clear) : editDelete(a); })
          .keyText([](App& a) { return trackerKey(a, "Delete", "delete"); }),
      md::item(N_("Duplicate"), [](App& a) { editDuplicate(a); })
          .keyText([](App& a) { return editKeyOf(a, "duplicate"); })
          .when([](App& a) { return !onPattern(a) && a.editFocus != App::EditFocus::Mixer; }),
      md::separator(),
      md::item(N_("Select all"), [](App& a) { onPattern(a) ? trackerview::blockOp(a, trackerview::BlockOp::SelectAll) : editSelectAll(a); })
          .keyText([](App& a) { return onPattern(a) ? "" : editKeyOf(a, "selectAll"); }),
      md::item(N_("Deselect"), [](App& a) { onPattern(a) ? trackerview::blockOp(a, trackerview::BlockOp::Deselect) : editDeselect(a); })
          .keyText([](App& a) { return onPattern(a) ? "" : editKeyOf(a, "deselect"); }),
      md::separator(),
      md::item(N_("Insert row"), [](App& a) { trackerview::insertRow(a, false); }).keyText([](App&) { return "Insert"; }).when(onPattern),
      md::item(N_("Insert row in every track"), [](App& a) { trackerview::insertRow(a, true); }).keyText([](App&) { return "Shift+Insert"; }).when(onPattern),
      md::item(N_("Delete row"), [](App& a) { trackerview::deleteRow(a, false); }).when(onPattern),
      md::item(N_("Delete row in every track"), [](App& a) { trackerview::deleteRow(a, true); }).when(onPattern),
      md::item(nullptr, [](App& a) { trackerview::interpolate(a); })
          .text([](App&) {
            const int f = trackerview::cursorField();
            return std::string(i18n::tr(f == 3 ? N_("Interpolate pan") : f == 4 ? N_("Interpolate effect") : N_("Interpolate volume")));
          })
          .when(onPattern),
      md::item(N_("Stretch selection..."), [](App& a) { trackerview::stretchPrompt(a); }).when(onPattern),  // K-499 (GitHub #93)
      md::separator(),
      md::item(N_("Rename..."), "edit.rename", [](App& a) { renameFocused(a); }),
  };
  return m;
}

// K-106: the Tracker's pattern editor settings, at the top of its Pattern menu.
const md::Menu& trackerPatternDef() {
  static const md::Menu m = {
      md::item(N_("Edit mode"), [](App&) { trackerview::setEditMode(!trackerview::editMode()); })
          .check([](App&) { return trackerview::editMode(); })
          .keyText([](App&) { return "Esc"; }),
      md::submenu(N_("Edit step"), {md::provider([](App&) {
                    for (int n = 0; n <= 16; ++n)
                      if (ImGui::MenuItem(std::to_string(n).c_str(), nullptr, trackerview::editStep() == n)) trackerview::setEditStep(n);
                  })}),
      md::item(N_("Follow playback in the pattern"), [](App&) { trackerview::setFollow(!trackerview::follow()); }).check([](App&) { return trackerview::follow(); }),
      md::submenu(N_("Columns"),
                  {md::item(N_("One more note column"), [](App& a) { trackerview::addColumn(a, 1); }),
                   md::item(N_("One note column fewer"), [](App& a) { trackerview::addColumn(a, -1); }),
                   md::separator(),
                   md::item(N_("Volume"), [](App& a) { a.settings.set("tracker.volumeColumn", !a.settings.getBool("tracker.volumeColumn")); })
                       .check([](App& a) { return a.settings.getBool("tracker.volumeColumn"); }),
                   md::item(N_("Pan"), [](App& a) { a.settings.set("tracker.panColumn", !a.settings.getBool("tracker.panColumn")); })
                       .check([](App& a) { return a.settings.getBool("tracker.panColumn"); }),
                   md::item(N_("Effect"), [](App& a) { a.settings.set("tracker.effectColumn", !a.settings.getBool("tracker.effectColumn")); })
                       .check([](App& a) { return a.settings.getBool("tracker.effectColumn"); })}),
      md::submenu(N_("Row numbers"),
                  {md::item(N_("Hexadecimal"), [](App& a) { a.settings.set("tracker.rowBase", std::string("hex")); })
                       .check([](App& a) { return a.settings.getString("tracker.rowBase") != "dec"; }),
                   md::item(N_("Decimal"), [](App& a) { a.settings.set("tracker.rowBase", std::string("dec")); })
                       .check([](App& a) { return a.settings.getString("tracker.rowBase") == "dec"; })}),
      md::separator(),
  };
  return m;
}

// K-106: the Tracker's windows and panels: Studio's View less what the Tracker names otherwise
// (the pages and header screens in View's first part) and Undo history (in Edit), so no command
// shows twice under two names.
bool trackerDuplicate(const md::Entry& e) {
  static const char* const keys[] = {"view.playlist", "view.channelRack", "view.pianoRoll", "view.score", "view.mixer", "view.lfoBoard", "edit.history", "view.closePlugins"};
  for (const char* k : keys)
    if (e.key && std::string(e.key) == k) return true;
  static const char* const labels[] = {"Pads", "Channel settings", "Panels"};
  for (const char* l : labels)
    if (e.label && std::string(e.label) == l) return true;
  return false;
}
const md::Menu& trackerViewDef() {
  static const md::Menu m = [] {
    md::Menu out;
    // The zoom group is Song > Zoom's (the playlist's zoom keys clash with the pattern's PgUp,
    // PgDn and Home); it runs from its heading to the Layout heading.
    bool zoom = false;
    for (const md::Entry& e : md::studio(4)) {
      if (e.kind == md::Kind::Heading) zoom = e.dynLabel != nullptr;
      if (zoom) continue;
      if (!trackerDuplicate(e)) {
        out.push_back(e);
        // The panels the Tracker has no page or screen for, as the first row under the Windows
        // heading. K-534 D2, user decision of 2026-12-13: this is where the drawn menu has always
        // shown it (it used to follow Clips' own Stage row, the group's first), so it stays here
        // now that row is gone.
        if (e.kind == md::Kind::Heading && e.label && std::string(e.label) == "Windows")
          out.push_back(md::submenu(N_("Panels"), {md::provider([](App& a) { layoutparts::panelsMenu(a, true); })}));
      }
    }
    return out;
  }();
  return m;
}

const md::Menu* blockMenu(menustyle::Block b) {
  using B = menustyle::Block;
  switch (b) {
    case B::File: return &md::studio(0);
    case B::Edit: return &md::studio(1);
    case B::Add: return &md::studio(2);
    case B::Patterns: return &md::studio(3);
    case B::View: return &md::studio(4);  // its Layout section holds the presets (K-79)
    case B::Options: return &md::studio(5);
    case B::Tools: return &md::studio(6);
    case B::Help: return &md::studio(7);
    case B::Navigate: return &navigateDef();
    case B::Record: return &recordDef();
    case B::Pages: return &pagesDef();
    case B::TrackerEdit: return &trackerEditDef();
    case B::TrackerPattern: return &trackerPatternDef();
    case B::TrackerView: return &trackerViewDef();
    default: return nullptr;
  }
}

}  // namespace

// K-112B (checkpoint 39), as the reference's Track menu behaves: a new track right below the current
// one with its settings (name, colour, height) and none of its clips.
namespace {
std::vector<int> selectedTracks(const App& a) {
  std::vector<int> v(a.playlist.trackSel.begin(), a.playlist.trackSel.end());
  if (v.empty())
    if (const int f = trackmemo::focusTrack(a); f >= 0) v.push_back(f);
  const int n = static_cast<int>(a.doc.song().tracks.size());
  v.erase(std::remove_if(v.begin(), v.end(), [n](int t) { return t < 0 || t >= n; }), v.end());
  return v;
}
}  // namespace

void tracksMuteSelected(App& a) {
  const std::vector<int> v = selectedTracks(a);
  if (v.empty()) return;
  const bool to = !a.doc.song().tracks[static_cast<size_t>(v.front())].muted;
  a.doc.editSong(to ? "mute track" : "unmute track", [&](Song& x) {
    for (const int t : v) x.tracks[static_cast<size_t>(t)].muted = to;
  });
}

void tracksSoloSelected(App& a) {
  // R05-03: as the reference's S (Toggle Channel Strip Solo): solo is the track's channel strip's own
  // state. Other tracks go quiet without being muted, so their M stays as the person set it, and
  // ending the solo leaves every mute as it was.
  const std::vector<int> v = selectedTracks(a);
  const Song& s = a.doc.song();
  std::vector<ObjectId> strips;
  for (const int t : v)
    if (const MixerTrack* m = trackmodel::trackStrip(s, t); m && std::find(strips.begin(), strips.end(), m->id) == strips.end()) strips.push_back(m->id);
  if (strips.empty()) {
    a.setHint(i18n::tr("This track has no channel strip to solo yet"));
    return;
  }
  bool all = true;
  for (const ObjectId id : strips) all = all && s.mixerTrack(id)->solo;
  const bool to = !all;
  a.doc.editSong(to ? "solo track" : "unsolo track", [&](Song& x) {
    for (MixerTrack& m : x.mixer)
      if (std::find(strips.begin(), strips.end(), m.id) != strips.end()) m.solo = to, m.soloAlone = false;
  });
}

namespace {
// The selected tracks when they are one run of neighbours outside any stack, sorted; else empty.
std::vector<int> stackRun(App& a) {
  std::vector<int> v = selectedTracks(a);
  std::sort(v.begin(), v.end());
  const Song& s = a.doc.song();
  if (v.empty() || static_cast<int>(s.tracks.size()) >= kMaxPlaylistTracks) return {};
  for (size_t k = 0; k < v.size(); ++k)
    if ((k > 0 && v[k] != v[k - 1] + 1) || ops::trackGroupOf(s, v[k]).first >= 0) return {};
  return v;
}
std::vector<freeze::Unit> frozenTargets(App& a) {
  std::vector<freeze::Unit> out;
  for (const int t : selectedTracks(a)) {
    freeze::Unit u;
    if (freezeui::trackUnit(a.doc.song(), t, u)) out.push_back(u);
    else if (const Channel* ch = trackmodel::trackSound(a.doc.song(), t, nullptr)) out.push_back(freeze::channelUnit(ch->id));  // a free track: the sound it plays
  }
  return out;
}
}  // namespace

bool tracksCanStack(App& a) { return !stackRun(a).empty(); }

// K-254: the first selected track's instrument, its notes in the current pattern, to audio.
void tracksRenderMenu(App& a) {
  const std::vector<int> v = selectedTracks(a);
  const Channel* ch = v.empty() ? nullptr : trackmodel::trackSound(a.doc.song(), v.front(), nullptr);
  if (ch) renderui::channelMenu(a, ch->id);
}

// As the reference's Create Track Stack: a new track above the selected ones holds them (Gridline's
// track group: the head folds and colours them), one undo step, the new stack selected.
void tracksCreateStack(App& a) {
  const std::vector<int> v = stackRun(a);
  if (v.empty()) {
    a.setHint(i18n::tr("Select neighbouring tracks that are not in a stack yet"));
    return;
  }
  const int at = v.front(), n = static_cast<int>(v.size());
  a.later([&a, at, n] {
    a.doc.editSong("create track stack", [&](Song& x) {
      PlaylistTrack head;
      head.name = "Track stack";
      head.groupSize = n;
      x.tracks.insert(x.tracks.begin() + at, head);
      for (Clip& c : x.playlist)
        if (c.track >= at) ++c.track;
    });
    a.playlist.trackSel = {at};
  });
}

bool tracksCanFreeze(App& a) { return !frozenTargets(a).empty(); }
bool tracksFrozen(App& a) {
  const std::vector<freeze::Unit> u = frozenTargets(a);
  return !u.empty() && freeze::frozen(a.doc.song(), u.front());
}
void tracksFreeze(App& a) {
  const std::vector<freeze::Unit> u = frozenTargets(a);
  if (u.empty()) {
    a.setHint(i18n::tr("This track has no instrument or audio of its own to freeze"));
    return;
  }
  if (freeze::frozen(a.doc.song(), u.front())) a.later([&a, u] { freezeui::unfreezeUnits(a, u); });
  else a.later([&a, u] { freezeui::freezeUnits(a, u); });
}

void tracksBounceInPlace(App& a) {
  std::vector<int> v = selectedTracks(a);
  std::sort(v.rbegin(), v.rend());  // from the last: a bounce below one track never moves another's
  const std::string dir = renderedDir(a);
  const double sr = a.engine.sampleRate();
  a.later([&a, v, dir, sr] {
    int done = 0, refused = 0;
    a.doc.beginGroup("bounce tracks in place");
    for (const int t : v) {
      ObjectId nid = kNoId;
      if (!a.doc.editSong("bounce track", [&](Song& x) { nid = bounceTrack(x, t, dir, sr); })) ++refused;  // K-581
      else if (nid != kNoId) ++done;
    }
    a.doc.endGroup();
    if (done || !refused) a.notify(done ? i18n::tr("Bounced in place: the original regions are muted") : i18n::tr("Nothing to bounce on the selected tracks"), done == 0);
  });
}

void regionsBounceInPlace(App& a) {
  std::set<ObjectId> sel;
  for (const ObjectId id : a.playlist.selected)
    if (const Clip* c = a.doc.song().clip(id); c && !trackmodel::laneSetClip(a.doc.song(), *c)) sel.insert(id);
  if (sel.empty()) {
    a.setHint(i18n::tr("Select the regions to bounce first"));
    return;
  }
  const std::string dir = renderedDir(a);
  const double sr = a.engine.sampleRate();
  a.later([&a, sel, dir, sr] {
    ObjectId nid = kNoId;
    if (!a.doc.editSong("bounce regions in place", [&](Song& x) { nid = consolidateClips(x, sel, dir, sr, true); })) return;
    if (nid != kNoId) a.playlist.selected = {nid};
    else a.notify(i18n::tr("Nothing to render"), true);
  });
}

// Every selected track goes (one undo step), the current one when none is selected; one track always stays.
void tracksDeleteSelected(App& a) {
  std::vector<int> del(a.playlist.trackSel.begin(), a.playlist.trackSel.end());
  if (del.empty()) del.push_back(currentTrack(a));
  a.later([&a, del] {
    auto run = [&a, del] { livelook::afterRecording(a, del, [&a](const std::vector<int>& del) {
      a.doc.beginGroup("delete tracks");
      for (auto it = del.rbegin(); it != del.rend(); ++it)
        if (a.doc.song().tracks.size() > 1) ops::deletePlaylistTrack(a.doc, *it, false);
      a.doc.endGroup();
      // R02-14: a track is always selected: the one that took the first deleted one's place.
      const int n = static_cast<int>(a.doc.song().tracks.size());
      a.playlist.trackSel.clear();
      if (n > 0) a.playlist.trackSel.insert(std::min(*std::min_element(del.begin(), del.end()), n - 1));
    }); };
    if (del.size() > 1) {
      a.confirm = {};
      a.confirm.open = true;
      a.confirm.title = i18n::plural(static_cast<long>(del.size()), "Delete %d track?", "Delete %d tracks?");
      a.confirm.subtitle = i18n::tr("Their clips and unused instruments are removed. Undo brings them back.");
      a.confirm.okLabel = i18n::N_("Delete");
      a.confirm.action = std::move(run);
    } else {
      run();
    }
  });
}

// A marker at the bar nearest the song position (the reference rounds a new marker to the nearest bar).
void tracksAddMarker(App& a) {
  const Song& s = a.doc.song();
  const MeterMap mm(s);
  const Tick pos = static_cast<Tick>(a.engine.position());
  const Tick from = mm.barStartAt(pos), to = mm.nextBar(from);
  const Tick at = pos - from <= to - pos ? from : to;
  for (const Marker& m : s.markers)  // R02-16: one marker per position; a second would hide the first's name
    if (m.pos == at) {
      a.setHint(i18n::tr("A marker is already at this bar: ") + m.name);
      return;
    }
  ops::addMarker(a.doc, at, ops::nextMarkerName(s));
}

// Split: the selected clips at the song position; with nothing selected nothing splits, as there.
void tracksSplitAtPlayhead(App& a) {
  if (!a.playlist.selected.empty()) splitClipsAtPlayhead(a);
}

namespace {
// The Tracker bar shows each command once (K-106, one control each): the shared blocks lose the
// rows another Tracker menu already has (Song mode: Song; Metronome and the typing keyboard:
// Options' Recording and metronome; New pattern: Pattern; Length: the header's Rows). K-314 (C-04): the
// Metronome stays in Recording and metronome (the header's button is its other control).
bool trackerDrops(menustyle::Block b, const md::Entry& e) {
  using B = menustyle::Block;
  const std::string key = e.key ? e.key : "", label = e.label ? e.label : "";
  if (b == B::Options) return key == "transport.songMode" || label == "Song mode" || key == "options.metronome" || key == "options.typingKeyboard" || label == "Typing keyboard options";
  if (b == B::Add) return key == "pattern.new";
  if (b == B::Patterns) return e.kind == md::Kind::Submenu && label == "Length";  // T-26: the header's Rows is the one control
  if (b == B::Record)  // its options submenu has the same switch
    return e.kind != md::Kind::Submenu && key == "options.typingKeyboard";
  return false;
}
// T-26: the shortcuts the Tracker's menus do not show: the playlist's zoom keys (PgUp, PgDn and
// Home move the pattern's cursor here), Find empty's Shift/Ctrl+F4 (the pattern editor copies the
// track and the pattern with them), and F10 on MIDI settings (F10 opens the general page and, in
// the pattern editor, jumps rows).
bool trackerKeyless(const md::Entry& e) {
  const std::string key = e.key ? e.key : "", label = e.label ? e.label : "";
  return key == "playlist.zoomIn" || key == "playlist.zoomOut" || key == "playlist.zoomFit" || key == "pattern.findFirstEmpty" ||
         key == "pattern.findNextEmpty" || (key == "view.settings" && label == "MIDI settings...");
}
void trackerFilter(menustyle::Block b, const md::Menu& in, md::Menu& out) {
  for (const md::Entry& e : in) {
    if (trackerDrops(b, e)) continue;
    md::Entry x = e;
    if (x.kind == md::Kind::Item && trackerKeyless(x)) x.dynKey = [](App&) -> const char* { return nullptr; };
    if (x.kind == md::Kind::Submenu) {
      x.children.clear();
      trackerFilter(b, e.children, x.children);
    }
    // TRK-1118: Clone is the Tracker's Duplicate pattern (shown at once, one undo step), with a second
    // row that also puts the copy in the song after the current entry.
    const bool clone = b == menustyle::Block::Patterns && x.kind == md::Kind::Item && x.key && std::string(x.key) == "pattern.clone";
    if (clone) {
      x.label = N_("Duplicate pattern");
      x.run = [](App& a) { trackerview::duplicatePattern(a, false); };
    }
    out.push_back(std::move(x));
    if (clone) {
      out.push_back(md::item(N_("Duplicate into the song"), [](App& a) { trackerview::duplicatePattern(a, true); })
                         .when([](App& a) { return a.doc.song().pattern(a.curPattern) != nullptr; }));
    }
  }
}
const md::Menu* trackerBlock(menustyle::Block b, const md::Menu* def) {
  using B = menustyle::Block;
  static std::map<int, md::Menu> cache;
  if (!def || (b != B::Options && b != B::Add && b != B::Navigate && b != B::Patterns && b != B::Record)) return def;
  auto it = cache.find(static_cast<int>(b));
  if (it == cache.end()) {
    md::Menu out;
    trackerFilter(b, *def, out);
    it = cache.emplace(static_cast<int>(b), std::move(out)).first;
  }
  return &it->second;
}
}  // namespace

void drawStyleMenu(App& a, const menustyle::Menu& m, imhook::MenuWalker* w) {
  bool first = true;
  const bool tracker = layoutui::menuStyle(a) == layout::Preset::Tracker;
  for (const menustyle::Item& it : m.items) {
    const md::Menu* def = tracker ? trackerBlock(it.block, blockMenu(it.block)) : blockMenu(it.block);
    if (it.submenu) {
      if (!first) {
        if (w) w->separator(nullptr);
        else ImGui::Separator();
      }
      const char* lab = i18n::tr(it.submenu);
      if (w ? w->beginMenu(lab, true) : ImGui::BeginMenu(lab)) {
        if (def) md::emit(a, *def, w);
        if (w) w->endMenu();
        else ImGui::EndMenu();
      }
    } else if (def) {
      md::emit(a, *def, w);
    }
    first = false;
  }
}

}  // namespace gl
