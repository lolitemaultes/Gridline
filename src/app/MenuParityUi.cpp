// Gridline — J-27 menu parity sweep: menu entries (see MenuParityUi.h).
// Captions are Gridline's own wording; the operations live in
// core/MenuParity (undoable, tested) and engine/NoteFxBurn.
#include "../packs/modulation/modulation_ui.h"
#include "../engine/TimeStretch.h"
#include "../engine/KerfMarks.h"
#include "../core/I18n.h"
#include "MenuParityUi.h"
#include "RecordMoreUi.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <set>
#include "../../third_party/imgui/imgui.h"
#include "../core/MenuOpsExtra.h"
#include "../core/MenuParity.h"
#include "../core/NoteTools.h"
#include "../core/PatternAutomation.h"
#include "../core/PluginParams.h"
#include "../core/ProjectInterop.h"
#include "../core/StepNotes.h"
#include "../engine/NoteFxBurn.h"
#include "../host/HostedPlugins.h"
#include "App.h"
#include "AutomationEditor.h"
#include "BrowserUi.h"
#include "ContextMenus.h"
#include "ExportUi.h"
#include "Midi.h"
#include "Keys.h"
#include "LayoutPresets.h"
#include "LiveLook.h"
#include "ScriptUi.h"
#include "Widgets.h"
#include "Windows.h"
#include "../core/SafeFs.h"

namespace gl::menuparity {

namespace fs = std::filesystem;
using namespace menus;

namespace {

ops::ScoreLog scoreLog;
std::multiset<int> heldPitches;  // MIDI input notes held now (played chord display)
bool dumpReplaces = false;

std::vector<ObjectId> selectedChannels(const App& a) {
  std::vector<ObjectId> out;
  for (const auto& c : a.doc.song().channels)
    if (a.selChannels.count(c.id) || c.id == a.selChannel) out.push_back(c.id);
  return out;
}

std::set<ObjectId> selectedClipsOfKind(const App& a, ClipKind k) {
  std::set<ObjectId> out;
  for (const auto& c : a.doc.song().playlist)
    if (c.kind == k && a.playlist.selected.count(c.id)) out.insert(c.id);
  return out;
}

void report(App& a, int n, const std::string& done, const std::string& none) {
  a.notify(n > 0 ? done + " (" + std::to_string(n) + ")" : none);
}

const char* const kDeclick[] = {"Off", "Out only", "Transient", "Generic", "Smooth"};

void declickItems(App& a, const std::vector<ObjectId>& chans) {
  for (int k = 0; k < 5; ++k)
    if (ImGui::MenuItem(kDeclick[k], nullptr, false, !chans.empty()))
      report(a, ops::setSamplerDeclick(a.doc, chans, k), "Declicking changed", "No sampler channel to change");
}

// J-87 / J-153 / J-157: the time modes and their hints (engine/TimeStretch::modeName,
// modeHint) and the render interpolation name (engine/Render), marked here for the
// translation catalogue.
[[maybe_unused]] constexpr const char* kTimeModeText[] = {
    i18n::N_("Resample"), i18n::N_("Stretch"), i18n::N_("Rubber Band"), i18n::N_("Realtime (band-limited sinc)"),
    i18n::N_("Resample: pitch and speed change together, like a turntable"),
    i18n::N_("Rubber Band R3: sharper drums and transients, more CPU"),
    i18n::N_("Stretch: Gridline's engine, smooth on sustained sounds")};

void timeModeItems(App& a) {
  const auto sel = selectedClipsOfKind(a, ClipKind::Audio);
  if (livelook::active(a)) {
    // Checkpoint 55 (N54-08): in Clips each choice once, under whom it applies to (the separators'
    // headings did not show in its menus, so the three modes read as listed twice).
    for (int group = 0; group < 2; ++group) {
      if (!ImGui::BeginMenu(group == 0 ? i18n::tr("Every audio clip") : i18n::tr("Selected audio clips"), group == 0 || !sel.empty())) {
        continue;
      }
      for (const stretch::Mode mode : stretch::kChoices) {
        ImGui::PushID(static_cast<int>(mode));
        if (ImGui::MenuItem(i18n::tr(stretch::modeName(mode)))) {
          report(a, ops::setAudioClipTimeMode(a.doc, group == 0 ? decltype(sel){} : sel, static_cast<int>(mode)), "Audio clips switched",
                 "Nothing to switch");
        }
        ui::Tooltip(stretch::modeHint(mode));
        ImGui::PopID();
      }
      ImGui::EndMenu();
    }
    return;
  }
  for (int group = 0; group < 2; ++group) {
    ImGui::SeparatorText(group == 0 ? i18n::tr("Every audio clip") : i18n::tr("Selected audio clips"));
    ImGui::PushID(group);
    for (const stretch::Mode mode : stretch::kChoices) {  // J-153 / J-157: Stretch, Rubber Band or Resample
      const int m = static_cast<int>(mode);
      ImGui::PushID(m);
      if (ImGui::MenuItem(i18n::tr(stretch::modeName(mode)), nullptr, false, group == 0 || !sel.empty()))
        report(a, ops::setAudioClipTimeMode(a.doc, group == 0 ? decltype(sel){} : sel, m), "Audio clip channels switched",
               "Nothing to switch");
      ui::Tooltip(stretch::modeHint(mode));
      ImGui::PopID();
    }
    ImGui::PopID();
  }
}

}  // namespace

int dumpScoreLogNow(App& a, double seconds) {
  const Song& s = a.doc.song();
  if (!s.pattern(a.curPattern) || !s.channel(a.selChannel) || scoreLog.events.empty()) return 0;
  return ops::dumpScoreLog(a.doc, a.curPattern, a.selChannel, scoreLog, a.now, seconds, dumpReplaces);
}

namespace {

void scoreLogItems(App& a) {
  const Song& s = a.doc.song();
  const bool target = s.pattern(a.curPattern) && s.channel(a.selChannel);
  ImGui::TextDisabled(i18n::tr("%d logged note events"), static_cast<int>(scoreLog.events.size()));
  if (ImGui::BeginMenu(i18n::tr("Put the notes played in the last"), target && !scoreLog.events.empty())) {
    for (int m : {1, 2, 5, 10, 20, 30}) {
      std::string l = std::to_string(m) + (m == 1 ? " minute" : " minutes");
      if (ImGui::MenuItem(l.c_str())) {
        int n = ops::dumpScoreLog(a.doc, a.curPattern, a.selChannel, scoreLog, a.now, m * 60.0, dumpReplaces);
        a.notify(n ? std::to_string(n) + " notes put into " + s.pattern(a.curPattern)->name : std::string("No notes in that time"));
        if (n) a.openPianoRoll(a.selChannel);
      }
    }
    ImGui::Separator();
    ImGui::MenuItem(livelook::active(a) ? i18n::tr("Replace the clip's notes") : i18n::tr("Replace the channel's notes"), nullptr, &dumpReplaces);
    ImGui::EndMenu();
  }
  if (!target) ImGui::TextDisabled("%s", livelook::active(a) ? i18n::tr("Select a MIDI clip first") : i18n::tr("Select a pattern and a channel first"));
  if (ImGui::MenuItem(i18n::tr("Clear the log"), nullptr, false, !scoreLog.events.empty())) scoreLog.clear();
  ImGui::MenuItem(i18n::tr("Log MIDI input notes"), nullptr, &scoreLog.enabled);
  if (ImGui::BeginMenu(i18n::tr("Keep notes for"))) {
    for (int m : {5, 10, 20, 30, 60}) {
      std::string l = std::to_string(m) + " minutes";
      if (ImGui::MenuItem(l.c_str(), nullptr, std::fabs(scoreLog.keepSeconds - m * 60.0) < 1)) scoreLog.keepSeconds = m * 60.0;
    }
    ImGui::EndMenu();
  }
}

std::string paramLabel(const App& a, ParamId p) {
  auto d = describeParam(a.doc.song(), p);
  return d ? paramDisplayName(a.doc.song(), p) : std::string();
}

}  // namespace

// ================================================================ main menu ====

void fileItems(App& a) {
  if (ImGui::MenuItem(i18n::tr("Save to a new project folder..."))) {
    std::string title = a.doc.song().info.title.empty() ? std::string("Untitled") : a.doc.song().info.title;
    fileDialog(a, "Save into a new project folder (with its samples)", true, {".gridline", ".json"}, title, [&a](const std::string& p) {
      fs::path in(p);
      std::string name = in.filename().string();
      for (const char* ext : {".json", ".gridline"})
        if (name.size() > std::strlen(ext) && name.compare(name.size() - std::strlen(ext), std::strlen(ext), ext) == 0)
          name.resize(name.size() - std::strlen(ext));
      if (name.empty()) name = "Project";
      const fs::path folder = in.parent_path() / name;
      std::error_code ec;
      fs::create_directories(folder, ec);
      if (ec) {
        a.notify("Could not create " + folder.string(), true);
        return;
      }
      // K-47: the copying is off the interface thread; the project then points at the copies (edits
      // made meanwhile stay), and is saved, as one step on the interface thread.
      const Song song = a.doc.song();
      const uint64_t epoch = a.doc.projectEpoch();
      exportui::startFileJob(a, i18n::N_("Saving into a new project folder"), song, [song, folder, name, epoch](const ExportControl& control) -> exportui::FileJobDone {
        Song s = song;
        CollectReport rep = collectFiles(s, (folder / "Samples").u8string(), "", &control);
        return [rep = std::move(rep), folder, name, epoch](App& app) {
          if (rep.cancelled) {
            app.notify("Saving into a new project folder was cancelled");
          } else if (!rep.error.empty()) {
            app.notify("Could not copy the samples: " + rep.error, true);
          } else if (app.doc.projectEpoch() != epoch) {
            app.notify("Copied the samples into " + folder.u8string() + ", but another project is open now");
          } else {
            bool moved = false;
            for (const auto& [from, to] : rep.moved) moved = moved || from != to;
            if (moved) app.doc.editSong("save to a new project folder", [&rep](Song& x) { relinkFiles(x, rep.moved); });
            if (app.saveProject((folder / fs::u8path(name + ".gridline")).u8string()))  // K-121: the new name
              app.notify("Saved into " + folder.u8string() + " (" + std::to_string(rep.copied) + " files copied" +
                         (rep.missing.empty() ? std::string(")") : ", " + std::to_string(rep.missing.size()) + " missing)"));
          }
        };
      });
    });
  }
  ui::Hint("Saves the project into a folder of its own, with copies of every sample it uses");
}

void exportItems(App& a) {
  if (ImGui::MenuItem(i18n::tr("Render again with the last settings..."))) exportui::openRenderAgain(a);
}

void addItems(App& a) {
  const ParamId last = a.doc.lastTouchedParam();
  const std::string name = paramLabel(a, last);
  std::string l = "Automation clip for the last moved control" + (name.empty() ? std::string() : " (" + name + ")");
  if (ImGui::MenuItem(l.c_str(), nullptr, false, !name.empty())) {
    ObjectId id = createAutomationClip(a, last);
    if (id) a.notify("Automation clip for " + name);
  }
}

void viewItems(App& a) {
  if (ImGui::MenuItem(i18n::tr("Project picker"))) browserui::showProjectTab(a);
  ui::Hint("The browser's project tab: patterns, channels, effects, automation and samples of this project");
}

void viewHintItems(App& a) {
  {
    const bool on = a.settings.getBool("ui.showPlayedChords");
    if (ImGui::MenuItem(i18n::tr("Show played chords in the hint bar"), nullptr, on)) a.settings.set("ui.showPlayedChords", !on);
    ui::Hint("Names the chord held on the MIDI keyboard (e.g. Am7, C/E) in the hint bar");
  }
}

void optionsItems(App& a) {
  if (!a.midi) return;
  const bool clock = a.midi->syncOut != SyncOut::Off;
  if (ImGui::MenuItem(i18n::tr("Send MIDI clock (master sync)"), nullptr, clock)) {
    a.midi->syncOut = clock ? SyncOut::Off : SyncOut::Clock;
    a.publishMidi();
    a.midi->save((fs::path(a.configDir()) / "midi.json").string());
  }
  ui::Hint("Other devices follow Gridline's tempo and transport (MIDI clock on the MIDI output; timecode in MIDI settings)");
}

void toolsControlItems(App& a) {
  const ParamId last = a.doc.lastTouchedParam(), prev = a.doc.previousTouchedParam();
  const std::string ln = paramLabel(a, last), pn = paramLabel(a, prev);
  if (ImGui::BeginMenu(("Last moved control" + (ln.empty() ? std::string() : ": " + ln)).c_str(), !ln.empty())) {
    knobContextMenu(a, last);  // (its Modulate submenu: K-245 macros, also for a control moved in a plugin's own interface)
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(("Control moved before it" + (pn.empty() ? std::string() : ": " + pn)).c_str(), !pn.empty())) {
    knobContextMenu(a, prev);
    ImGui::EndMenu();
  }
}

void toolsScoreLogItem(App& a) {
  if (ImGui::BeginMenu(i18n::tr("Score logger"))) {
    scoreLogItems(a);
    ImGui::EndMenu();
  }
}

void toolsNoteItems(App& a) {
  const std::string& script = lastPianoRollScript();
  // N50-09 (checkpoint 53): piano roll scripts are Studio's; Clips' note editor has none.
  if (!livelook::active(a) && ImGui::MenuItem(i18n::tr("Open the last piano roll script again"), nullptr, false, !script.empty())) openPianoRollScript(a, script);
  if (ImGui::MenuItem(i18n::tr("Save the note clipboard as a MIDI file"), nullptr, false, !a.piano.clipboard.empty())) {
    const std::string dir = browserui::contentDir(a, "Clipboard files");
    std::string path;
    for (int k = 1; k < 10000; ++k) {
      path = (fs::path(dir) / ("Notes " + std::to_string(k) + ".mid")).string();
      if (!safefs::existsAt(path)) break;
    }
    std::string err;
    if (writeMidiFile(path, ops::notesToMidiFile(a.piano.clipboard, a.doc.song().ppq, a.doc.song().tempo, "Notes"), &err))
      a.notify("Saved " + fs::path(path).filename().string() + " (browser: clipboard files)");
    else
      a.notify("Could not save the MIDI file: " + err, true);
  }
}

void toolsMacroItems(App& a) {
  const bool clips = livelook::active(a);  // N50-09: Clips' wording (its tracks, not playlist tracks)
  if (ImGui::MenuItem(clips ? i18n::tr("Lock every track") : i18n::tr("Lock every playlist track"))) ops::setAllTracksLocked(a.doc, true);
  if (ImGui::MenuItem(clips ? i18n::tr("Unlock every track") : i18n::tr("Unlock every playlist track"))) ops::setAllTracksLocked(a.doc, false);
  // N46-09: Clips has its own clip grid (scenes); the Studio live area is not one of its tools.
  if (!livelook::active(a) && ImGui::MenuItem(i18n::tr("Prepare the live area"))) {
    // K-112c (C44-07): in Clips, one clip to a slot of the clip grid (scene i: each track's i-th clip).
    Tick t = livelook::active(a) ? ops::prepareClipGrid(a.doc, std::max<Tick>(1, a.doc.song().barTicks()) * livelook::kSceneBars) : ops::prepareLiveArea(a.doc);
    a.notify(t && livelook::active(a) ? std::string("Clip grid ready: each track's clips one to a slot, scene by scene")
             : t ? std::string("Live area ready: each clip once per track at the song start") : std::string("Nothing to prepare"));
  }
  if (!livelook::active(a)) ui::Hint("Puts every different clip of each track once into a live area at the song start (the song moves right)");
  // Checkpoint 59 (N58-12): Clips offers no choice of stretch engine (the user's rule: one stretch and
  // pitch engine for every material); Studio keeps its FL-style channel time modes.
  if (!clips && ImGui::BeginMenu(i18n::tr("Audio clip channels"))) {
    timeModeItems(a);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(clips ? i18n::tr("Declicking of the selected clips") : i18n::tr("Declicking of the selected channels"))) {
    declickItems(a, selectedChannels(a));
    ImGui::EndMenu();
  }
}

void toolsCleanupItems(App& a) {
  if (ImGui::MenuItem(i18n::tr("Delete unused automation clips")))
    report(a, ops::deleteUnusedAutomationClips(a.doc), "Deleted unused automation clips", "No unused automation clips");
}

// ============================================================ context menus ====

void channelItems(App& a, ObjectId channel) {
  const Song& s = a.doc.song();
  const Channel* c = s.channel(channel);
  if (!c) return;
  // (Menu actions that add or remove channels run at the start of the next frame: App::later.)
  if (ImGui::MenuItem(i18n::tr("Clone with controller links")))
    a.later([&a, channel] { a.selectChannel(ops::cloneChannelWithLinks(a.doc, channel)); });
  ui::Hint("The copy follows the same MIDI controls and internal controllers as this channel");
}

void channelStepItems(App& a, ObjectId channel) {
  const Song& s = a.doc.song();
  const Channel* c = s.channel(channel);
  if (!c) return;
  const Pattern* p = s.pattern(a.curPattern);
  if (p && ImGui::MenuItem(i18n::tr("Repeat the first bar of steps"), nullptr, false, p->bars > 1 && p->steps.count(channel)))
    a.later([&a, pid = p->id, channel] { ops::autoFillSteps(a.doc, pid, channel); });  // next frame: the rack's channel menu
  printItems(a, channel);
}

void printItems(App& a, ObjectId channel, bool useful) {
  const Song& s = a.doc.song();
  const Channel* c = s.channel(channel);
  const Pattern* p = s.pattern(a.curPattern);
  if (!c || !p) return;
  const bool clipsWords = livelook::active(a);  // clips-audit (F11): a clip and its notes editor there
  if ((!useful || !c->noteFx.empty()) &&
      ImGui::MenuItem(clipsWords ? i18n::tr("Bake note effects into the clip") : i18n::tr("Bake note effects into the pattern"), nullptr, false,
                      !c->noteFx.empty())) {
    a.later([&a, pid = p->id, channel, name = p->name] {
      if (burnNoteFxToPattern(a.doc, pid, channel)) a.notify(i18n::tr("Note effects baked into ") + name);
      else a.notify(i18n::tr("Nothing to bake: the channel has no notes or steps here"));
    });
  }
  if (!useful || !c->noteFx.empty()) ui::Hint("Plays the channel's note effects (arpeggiator, chords, …) and writes their output as notes");
  const PluginInfo* info = findPlugin(c->plugin.type);
  auto print = [&a, pid = p->id, channel, name = p->name](SeqPart part) {
    a.later([&a, pid, channel, name, part] {
      if (printSequenceToPattern(a.doc, pid, channel, part)) a.notify(i18n::tr("Sequence written into ") + name);
      else a.notify(i18n::tr("Nothing to write: the sequence played no notes in this pattern"));
    });
  };
  if (info && !info->sequencerParams.empty()) {
    if (sequencerPartsOn(s, channel)) {  // arpeggiator and clip player both on: one of them, so nothing doubles
      if (ImGui::BeginMenu(clipsWords ? i18n::tr("Write the sequence into the clip") : i18n::tr("Write the sequence to the piano roll"))) {
        if (ImGui::MenuItem(i18n::tr("The arpeggiator's notes"))) print(SeqPart::Arpeggiator);
        ui::Hint("Writes what the arpeggiator plays and switches the arpeggiator and the clip player off");
        if (ImGui::MenuItem(i18n::tr("The clip player's notes"))) print(SeqPart::ClipPlayer);
        ui::Hint("Writes what the clip player plays and switches it off: the arpeggiator goes on playing the written notes");
        ImGui::EndMenu();
      }
    } else {
      if (ImGui::MenuItem(clipsWords ? i18n::tr("Write the sequence into the clip") : i18n::tr("Write the sequence to the piano roll"), nullptr, false,
                          sequencerOn(s, channel)))
        print(SeqPart::Whole);
      ui::Hint(sequencerOn(s, channel) ? "Plays the instrument's own sequencer over the pattern, writes its notes into the piano roll and switches the sequencer off"
                                       : "Switch the instrument's sequencer on to write what it plays into the piano roll");
    }
  }
  bool hosted = false;
  if (!sendsMidi(a, channel, &hosted)) return;
  if (hosted) {
    if (ImGui::MenuItem(i18n::tr("Write its MIDI output to the piano roll"))) {
      a.later([&a, pid = p->id, channel, name = c->name] {
        const ObjectId made = printMidiOutputToPattern(a.doc, pid, channel);
        const Pattern* np = a.doc.song().pattern(made);
        if (np) {
          a.curPattern = made;
          a.notify(i18n::tr("MIDI output written into ") + np->name);
        } else {
          a.notify(i18n::tr("Nothing to write: the plugin sent no notes in this pattern"));
        }
      });
    }
    ui::Hint("Plays the pattern once and writes the notes the plugin sends into a new pattern, on the channel that plays them");
  }
  const bool recording = a.outTake.active() && a.outTake.channel() == channel;
  if (ImGui::MenuItem(recording ? i18n::tr("Stop recording its MIDI output") : i18n::tr("Record this plugin's MIDI output into a pattern"))) {
    if (recording) a.later([&a] { stopMidiOutTake(a); });
    else a.later([&a, channel] { startMidiOutTake(a, channel); });
  }
  ui::Hint(recording ? "Keeps what it sent so far in a new pattern" : "Plays the transport and records the notes it sends; stop the transport to keep them in a new pattern");
}

bool sendsMidi(App& a, ObjectId channel, bool* hosted) {
  if (hosted) *hosted = false;
  const Channel* c = a.doc.song().channel(channel);
  if (!c) return false;
  if (auto rt = a.builder.channelRuntime(channel); rt && rt->gen && rt->type == c->plugin.type)
    if (host::HostedInstance* hi = host::hostedInstance(rt->gen.get())) {
      if (hosted) *hosted = true;
      return hi->hasMidiOutput();
    }
  const PluginInfo* info = findPlugin(c->plugin.type);
  return info && info->midiOutput;
}

void startMidiOutTake(App& a, ObjectId channel) {
  const Song& s = a.doc.song();
  const Channel* c = s.channel(channel);
  const Pattern* p = s.pattern(a.curPattern);
  if (!c || !p) return;
  if (a.engine.mode() == PlayMode::Song) {  // from the bar where it starts
    const Tick bar = std::max<Tick>(1, s.barTicks());
    const Tick at = std::max<Tick>(0, static_cast<Tick>(a.engine.position()));
    a.outTake.begin(a.engine, channel, p->id, 0, at / bar * bar);
  } else {
    a.outTake.begin(a.engine, channel, p->id, std::max<Tick>(1, s.patternContentLength(*p)));
  }
  a.outTakePlayed = a.engine.playing();
  if (!a.engine.playing()) a.startPlayback();
  a.notify(i18n::tr("Recording the MIDI output of ") + c->name + i18n::tr(": stop the transport to keep it"));
}

void stopMidiOutTake(App& a) {
  if (!a.outTake.active()) return;
  const ObjectId ch = a.outTake.channel();
  const Channel* c = a.doc.song().channel(ch);
  const std::string name = c ? c->name : std::string();
  const ObjectId made = c ? a.outTake.end(a.doc, a.engine, midiOutputTarget(a.doc.song(), ch)) : kNoId;
  if (!c) a.outTake.cancel(a.engine);
  a.outTakePlayed = false;
  if (const Pattern* np = a.doc.song().pattern(made)) {
    a.notify(i18n::tr("MIDI output of ") + name + i18n::tr(" recorded into ") + np->name);
  } else if (c) {
    a.notify(i18n::tr("Nothing recorded: ") + name + i18n::tr(" sent no notes"));
  }
}

void midiOutTakeFrame(App& a) {
  if (!a.outTake.active()) return;
  if (!a.doc.song().channel(a.outTake.channel())) {  // its channel went
    a.outTake.cancel(a.engine);
    return;
  }
  a.outTake.poll(a.engine);
  if (a.engine.playing()) {
    a.outTakePlayed = true;
  } else if (a.outTakePlayed) {
    stopMidiOutTake(a);  // stopped: kept in one undo step
  }
}

void channelSampleItems(App& a, ObjectId channel) {
  const Channel* c = a.doc.song().channel(channel);
  if (!c) return;
  {  // the channel's sample in a new channel of a sample-based instrument
    const PluginInfo* pi = findPlugin(c->plugin.type);
    const bool hasSample = pi && pi->usesSample && !c->plugin.data.empty() && c->plugin.data[0] != '{' &&
                           (c->plugin.data.find('\n') == std::string::npos || kerfmarks::hasNames(c->plugin.data));  // J-182: Kerf's names
    if (hasSample && ImGui::BeginMenu(i18n::tr("Open the sample in a new channel"))) {  // K-158: only a channel with a sample shows it
      const std::string path = kerfmarks::pathOf(c->plugin.data);
      for (const char* type : {"gl.sampler", "gl.granular", "gl.slicer"})
        if (const PluginInfo* ti = findPlugin(type); ti && ImGui::MenuItem(ti->name.c_str()))
          a.later([&a, t = std::string(type), path] { a.showNewInstrument(a.addInstrument(t, path)); });
      ImGui::EndMenu();
    }
  }
}

void channelLayerItems(App& a, ObjectId channel) {
  const Channel* c = a.doc.song().channel(channel);
  if (!c) return;
  if (c->isLayer() && ImGui::BeginMenu(i18n::tr("Layer"))) {
    if (ImGui::MenuItem(i18n::tr("Put its channels in a new group")))
      a.later([&a, channel, name = c->name] {
        int g = ops::groupLayerChildren(a.doc, channel, name);
        if (g >= 0) a.notify("Group \"" + a.doc.song().channelGroups[static_cast<size_t>(g)].name + "\" created");
      });
    if (ImGui::MenuItem(i18n::tr("Delete its channels")))
      a.later([&a, channel] { report(a, ops::deleteLayerChildren(a.doc, channel), "Deleted the layer's channels", "No channels to delete"); });
    ImGui::EndMenu();
  }
}

void rackItems(App& a, const std::vector<ObjectId>& sel) {
  if (ImGui::MenuItem(i18n::tr("Swing mix for selected (type in)..."), nullptr, false, !sel.empty())) {
    std::vector<ObjectId> ids = sel;
    openPrompt("Swing mix for the selected channels (0-100 %)", "50", [&a, ids](const std::string& t) {
      const double v = std::clamp(std::atof(t.c_str()), 0.0, 100.0);
      ops::setSwingMix(a.doc, ids, static_cast<float>(v / 100.0));
    });
  }
  if (ImGui::BeginMenu(i18n::tr("Declicking of selected"), !sel.empty())) {
    declickItems(a, sel);
    ImGui::EndMenu();
  }
}

void rackAllItems(App& a) {
  if (ImGui::BeginMenu(i18n::tr("Audio clip channels"))) {
    timeModeItems(a);
    ImGui::EndMenu();
  }
}

void pianoEditItems(App& a) {
  const bool ok = pianoHasTarget(a);
  if (ImGui::MenuItem(i18n::tr("Delete all notes"), nullptr, false, ok))
    pianoEdit(a, "delete all notes", [](auto& n, auto& sel) { n.clear(), sel.clear(); });
  const Pattern* p = a.doc.song().pattern(a.curPattern);
  if (ImGui::BeginMenu(i18n::tr("Turn events into an automation clip"), p && !p->automation.empty())) {
    // (the edit replaces the pattern: the pick is acted on after the loop, J-169)
    const ObjectId pid = p->id;
    ParamId pick{kNoId, 0};
    for (const auto& lane : p->automation) {
      std::string l = patternAutoName(a.doc.song(), lane) + "##lane" + std::to_string(lane.owner) + "_" + std::to_string(lane.index);
      if (ImGui::MenuItem(l.c_str())) pick = ParamId{lane.owner, lane.index};
    }
    if (pick.owner != kNoId && ops::laneToAutomationClip(a.doc, pid, pick.owner, pick.index)) a.notify("Automation clip created in the playlist");
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Save the notes as a MIDI file..."), nullptr, false, ok)) {
    const Pattern* pat = a.doc.song().pattern(a.curPattern);
    std::vector<Note> notes = stepnotes::view(a.doc.song(), *pat, a.selChannel);  // K-22: rack steps too
    const int ppq = a.doc.song().ppq;
    const double bpm = a.doc.song().tempo;
    fileDialog(a, "Save notes as a MIDI file", true, {".mid"}, pat->name + ".mid", [&a, notes, ppq, bpm](const std::string& path) {
      std::string p2 = fs::path(path).extension().empty() ? path + ".mid" : path;
      std::string err;
      if (writeMidiFile(p2, ops::notesToMidiFile(notes, ppq, bpm, "Notes"), &err)) a.notify("Saved " + fs::path(p2).filename().string());
      else a.notify("Could not save: " + err, true);
    });
  }
}

void pianoToolItems(App& a) {
  const bool ok = pianoHasTarget(a);
  static bool removePart = false;
  if (ImGui::BeginMenu(i18n::tr("Keep notes by beat position"), ok)) {
    const Song& s = a.doc.song();
    struct Per {
      const char* name;
      Tick t;
    };
    // K-193: the piano roll's notes are pattern time: the pattern's own meter.
    const Pattern* cp = s.pattern(a.curPattern);
    const Tick beat = cp ? s.patternBeatTicks(*cp) : s.beatTicks(), bar = cp ? s.patternBarTicks(*cp) : s.barTicks();
    const Per pers[] = {{"Of every beat", beat}, {"Of every 2 beats", beat * 2}, {"Of every bar", bar}};
    for (const auto& per : pers)
      if (ImGui::BeginMenu(per.name)) {
        for (int parts : {2, 3, 4})
          for (int part = 1; part <= parts; ++part) {
            std::string l = (removePart ? "Remove part " : "Keep part ") + std::to_string(part) + " of " + std::to_string(parts);
            if (ImGui::MenuItem(l.c_str())) {
              const Tick period = per.t;
              const bool rm = removePart;
              pianoEdit(a, "keep notes by position", [&](auto& n, auto& sel) { ops::keepTimeSlot(n, sel, part, parts, period, rm); });
            }
          }
        ImGui::EndMenu();
      }
    ImGui::Separator();
    ImGui::MenuItem(i18n::tr("Remove the part instead"), nullptr, &removePart);
    ImGui::EndMenu();
  }
  if (ImGui::MenuItem(i18n::tr("Invert chords up"), nullptr, false, ok)) pianoEdit(a, "invert chords", [](auto& n, auto& s) { ops::invertChords(n, s, 1); });
  if (ImGui::MenuItem(i18n::tr("Invert chords down"), nullptr, false, ok)) pianoEdit(a, "invert chords", [](auto& n, auto& s) { ops::invertChords(n, s, -1); });
  const Channel* c = a.doc.song().channel(a.selChannel);
  if (ImGui::MenuItem(i18n::tr("Bake note effects into the notes"), nullptr, false, ok && c && !c->noteFx.empty()))
    burnNoteFxToPattern(a.doc, a.curPattern, a.selChannel);
  const PluginInfo* info = c ? findPlugin(c->plugin.type) : nullptr;
  if (info && !info->sequencerParams.empty() &&
      ImGui::MenuItem(i18n::tr("Write the sequence to the piano roll"), nullptr, false, sequencerOn(a.doc.song(), a.selChannel)))
    if (!printSequenceToPattern(a.doc, a.curPattern, a.selChannel)) a.notify(i18n::tr("Nothing to write: the sequence played no notes in this pattern"));
}

void pianoSelectItems(App& a) {
  if (ImGui::MenuItem(i18n::tr("Stacked notes (chords)"), nullptr, false, pianoHasTarget(a)))
    pianoEdit(a, "", [](auto& n, auto& s) { ops::selectStacked(n, s); });
}

void pianoViewItems(App& a) {
  const bool ok = pianoHasTarget(a);
  std::vector<Note> notes;
  ops::NoteSel sel;
  if (ok) {
    const Pattern* p = a.doc.song().pattern(a.curPattern);
    notes = stepnotes::view(a.doc.song(), *p, a.selChannel);  // K-22: the piano roll's list (selection indices)
    sel.assign(notes.size(), false);
    if (a.piano.selPattern == a.curPattern && a.piano.selChannel == a.selChannel)
      for (size_t i : a.piano.selected)
        if (i < sel.size()) sel[i] = true;
  }
  if (ImGui::MenuItem(i18n::tr("Scale highlighting from the notes"), nullptr, false, !notes.empty())) {
    auto g = ops::detectScale(notes, sel);
    if (g.scale > 0) {
      static const char* const keys[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
      a.piano.scaleRoot = g.root;
      a.piano.scale = g.scale;
      a.notify(std::string("Scale: ") + keys[g.root] + " " + tools::scales()[static_cast<size_t>(g.scale)].name + " (" +
               std::to_string(static_cast<int>(std::lround(g.fit * 100))) + "% of the notes)");
    }
  }
  const std::string chord = notes.empty() ? std::string() : ops::chordName(notes, sel);
  ImGui::TextDisabled(i18n::tr("Chord of the %s: %s"), pianoSelectionCount(a) ? "selection" : "notes", chord.empty() ? "\xE2\x80\x94" : chord.c_str());
}

void knobItems(App& a, ParamId pid) {
  if (!(pid == songParam(SongParam::Tempo))) return;
  if (ImGui::BeginMenu(i18n::tr("Tempo presets"))) {
    for (int bpm : {80, 90, 100, 110, 120, 130, 140, 150, 160}) {
      std::string l = std::to_string(bpm) + " BPM";
      if (ImGui::MenuItem(l.c_str(), nullptr, std::fabs(a.doc.song().tempo - bpm) < 0.001))
        a.doc.setParam(pid, bpm, false);
    }
    ImGui::EndMenu();
  }
}

// ================================================================== top bar ====

std::string positionText(App& a, double tick) {
  const int f = std::clamp(static_cast<int>(a.settings.getNumber("ui.timeFormat")), 0, static_cast<int>(ops::TimeFormat::Count) - 1);
  return ops::formatSongTime(a.doc.song(), tick, static_cast<ops::TimeFormat>(f), a.settings.getBool("ui.timeSteps"),
                             static_cast<int>(a.settings.getNumber("ui.smpteRate")));
}

void timeFormatMenu(App& a) {
  const int f = static_cast<int>(a.settings.getNumber("ui.timeFormat"));
  const int rate = static_cast<int>(a.settings.getNumber("ui.smpteRate"));
  ImGui::SeparatorText(i18n::tr("Song position shows"));
  if (ImGui::MenuItem(i18n::tr("Bars : beats : ticks"), nullptr, f == 0 && !a.settings.getBool("ui.timeSteps")))
    a.settings.set("ui.timeFormat", 0), a.settings.set("ui.timeSteps", false);
  if (ImGui::MenuItem(i18n::tr("Bars : steps : ticks"), nullptr, f == 0 && a.settings.getBool("ui.timeSteps")))
    a.settings.set("ui.timeFormat", 0), a.settings.set("ui.timeSteps", true);
  if (ImGui::MenuItem(i18n::tr("Minutes : seconds : hundredths"), nullptr, f == 1)) a.settings.set("ui.timeFormat", 1);
  if (ImGui::BeginMenu(i18n::tr("Timecode (SMPTE)"))) {
    const auto& rates = ops::smpteRates();
    for (size_t k = 0; k < rates.size(); ++k)
      if (ImGui::MenuItem(rates[k].name, nullptr, f == 2 && rate == static_cast<int>(k)))
        a.settings.set("ui.timeFormat", 2), a.settings.set("ui.smpteRate", static_cast<int>(k));
    ImGui::EndMenu();
  }
}

// GitHub #92: Smooth keeps its own choice (off at first: its Stop stops where the playhead is), so
// the box shows what Stop does in the layout it is ticked in.
static const char* returnToSeekKey() {
  return layoutui::active() == layout::Preset::Logic ? "transport.smoothRememberSeek" : "transport.rememberSeek";
}

bool returnsToSeek(const App& a) {
  return a.settings.getBool("transport.rememberSeek") ||
         (layoutui::active() == layout::Preset::Logic && a.settings.getBool("transport.smoothRememberSeek"));
}

void stopMenuItems(App& a) {
  const char* key = returnToSeekKey();
  const bool on = a.settings.getBool(key);
  if (ImGui::MenuItem(i18n::tr("Stop returns to the set position"), nullptr, on)) a.settings.set(key, !on);
  const bool stopEnd = a.settings.getBool("transport.stopAtEnd");
  if (ImGui::MenuItem(i18n::tr("Stop at end of song"), nullptr, stopEnd)) a.settings.set("transport.stopAtEnd", !stopEnd);
  ui::Hint(i18n::tr("Off: Song mode loops back to the start at the end of the song. On: playback stops at the end instead."));
  if (ImGui::MenuItem(i18n::tr("Panic: stop all sound"), keys::label("tools.stopSound"))) panicPressed(a);
  ui::Hint(i18n::tr("Silences everything at once: every note, delay and reverb tails, previews and plugins (pressing Stop twice does the same)"));
}

// J-49: the engine returns to the seek position. J-109: the first Stop also
// releases every sounding note (previews, held keys, pads, MIDI input) and
// stops the sample preview; Stop again while stopped is the panic.
void stopPressed(App& a) {
  recmore::cancelWait(a);  // K-123 (0.7.7): Stop ends a wait for the first note
  if (a.engine.stopPressed()) a.notify("All sound stopped");
}

// The transport's Stop button (a click, not Space or a remote): pressed while
// already stopped (a second click, or a double-click), it also puts the song
// and pattern position markers back at the beginning (the set position is
// cleared, so the next Stop returns there too).
// R02-11: the Tracks layout stops as the reference does: Space and the first Stop stop where the
// playhead is; Stop while stopped goes to the start, or to the cycle's start when Cycle is on.
void tracksStop(App& a) {
  if (a.engine.playing() && a.settings.getBool("transport.smoothRememberSeek")) {
    stopPressed(a);  // GitHub #92: "Stop returns to the set position" ticked in Smooth
    return;
  }
  if (a.engine.playing()) {
    a.engine.pause();
    a.engine.releaseAllNotes();
    return;
  }
  const PlaylistState& pst = a.playlist;
  if (pst.selEnd > pst.selStart && a.engine.mode() == PlayMode::Song) a.engine.setPosition(pst.selStart);
  else a.engine.stopToStart();
}

void stopButtonPressed(App& a) {
  if (layoutui::active() == layout::Preset::Logic) {
    tracksStop(a);
    return;
  }
  const bool wasStopped = !a.engine.playing();
  stopPressed(a);
  if (wasStopped) a.engine.stopToStart();
}

// ---- J-112: Play while a plugin plays on its own -----------------------------
//
// The rule: Play pressed while the transport (pattern or song) is STOPPED and
// a plugin is making sound through its own playback (Seltmann's pattern, Kerf's
// region play, the chord editor's progression preview, Loupe's Play in a slot
// or standalone, Shuttle's free-running held bar, the same inside Junction FX;
// see AudioEngine::pluginPlayback) does not start the transport: it stops that
// playback (AudioEngine::stopPluginPlayback: normal releases, tails ring on;
// the editors' Play buttons follow through the stop epoch) and says so on the
// hint line. The next Play starts the pattern / song as always. It applies to
// the Play command only: Space, the transport's Play button, the Play / Pause
// remote, MIDI controller, MMC and controller-script action; whichever window
// has the focus. Anything else that starts the transport (a playlist click
// with the play tool, "Play the group", a launched live clip, external sync)
// leaves plugin playback running alongside, as J-110 made it. Not plugin
// playback (Play starts the transport as before): keys held live (typed,
// clicked, pads, a MIDI keyboard), the browser's sample preview (it plays on
// over the song until it ends), effect tails after a Stop. Playing: Play is
// Pause / Stop as before (not here).
namespace {
std::string gPlayHint;
double gPlayHintUntil = 0;

std::string ownPlaybackName(App& a, const AudioEngine::OwnPlayback& o) {
  using OP = AudioEngine::OwnPlay;
  const Song& s = a.doc.song();
  auto pluginName = [](const std::string& type, const std::string& fallback) {
    const PluginInfo* pi = findPlugin(type);
    return pi && !pi->name.empty() ? pi->name : fallback;
  };
  switch (o.kind) {
    case OP::Instrument:
    case OP::EditorKey:
      if (const Channel* c = s.channel(o.id)) return pluginName(c->plugin.type, c->name);
      break;
    case OP::ChordPreview: return i18n::tr("the chord preview");
    case OP::Effect:
      if (const MixerTrack* m = s.mixerTrack(o.id); m && o.slot >= 0 && o.slot < static_cast<int>(m->slots.size()))
        return pluginName(m->slots[static_cast<size_t>(o.slot)].plugin.type, i18n::tr("a plugin"));
      break;
    case OP::EditorPreview: return pluginName("gl.edison", i18n::tr("a plugin"));
    case OP::None: break;
  }
  return i18n::tr("a plugin");
}
}  // namespace

bool playPressed(App& a) {
  if (a.engine.playing()) return false;
  const AudioEngine::OwnPlayback own = a.engine.pluginPlayback();
  if (own.kind == AudioEngine::OwnPlay::None) {
    // R04-06: in the Tracks layout, with Cycle on, playback starts at the cycle's start (the
    // reference's rule). A playhead already inside the cycle (stopped in place) plays on from there.
    const PlaylistState& pst = a.playlist;
    if (layoutui::active() == layout::Preset::Logic && pst.selEnd > pst.selStart && a.engine.mode() == PlayMode::Song) {
      const Tick at = static_cast<Tick>(a.engine.position());
      if (at < pst.selStart || at >= pst.selEnd) a.engine.setPosition(pst.selStart);
    }
    a.startPlayback();
    return true;
  }
  a.engine.stopPluginPlayback();
  char b[256];
  std::snprintf(b, sizeof b, i18n::tr("Stopped %s"), ownPlaybackName(a, own).c_str());
  gPlayHint = std::string(b) + "   (" +
              (a.engine.mode() == PlayMode::Song ? i18n::tr("press Play again to play the song") : i18n::tr("press Play again to play the pattern")) + ")";
  gPlayHintUntil = a.now + 4.0;
  std::printf("play: stopped plugin playback (%s)\n", ownPlaybackName(a, own).c_str());  // (dev checks read it)
  std::fflush(stdout);
  return false;
}

std::string playButtonHint(App& a) {
  if (a.engine.playing()) return "";
  const AudioEngine::OwnPlayback own = a.engine.pluginPlayback();
  if (own.kind == AudioEngine::OwnPlay::None) return "";
  char b[256];
  std::snprintf(b, sizeof b, i18n::tr("%s is playing on its own: Play stops it, press again to play (Space)"), ownPlaybackName(a, own).c_str());
  return b;
}

void panicPressed(App& a) {
  a.engine.stop();
  a.engine.panic();
  a.notify("All sound stopped");
}

void transportTick(App& a) {
  if (!gPlayHint.empty() && a.now < gPlayHintUntil && a.hint.empty()) a.setHint(gPlayHint);  // J-112
  if (heldPitches.size() >= 2 && a.settings.getBool("ui.showPlayedChords")) {
    std::vector<Note> held;
    for (int p : heldPitches) held.push_back(Note(0, 1, p, 100));
    const std::string name = ops::chordName(held, ops::NoteSel(held.size(), false));
    if (!name.empty() && a.hint.empty()) a.setHint("Playing " + name);
  }
}

void logMidi(App& a, const MidiMessage& m) {
  if (m.noteOn()) {
    scoreLog.noteOn(a.now, m.d1, m.d2);
    heldPitches.insert(m.d1);
  } else if (m.noteOff()) {
    scoreLog.noteOff(a.now, m.d1);
    if (auto it = heldPitches.find(m.d1); it != heldPitches.end()) heldPitches.erase(it);
  }
}

}  // namespace gl::menuparity
