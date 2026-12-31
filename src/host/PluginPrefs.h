// Gridline — plugin manager settings: extra scan folders, enabled formats,
// per-plugin "Run in sandbox", favourites and user categories. Stored in
// <config>/plugin-manager.json. Thread-safe.
#pragma once
#include <algorithm>
#include <map>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace gl::host {

// Wrapper "Processing" options of one hosted plugin type (plugin window →
// Settings), the counterparts of a plugin wrapper's processing switches.
struct HostOptions {
  // Use fixed size buffers: the plugin always processes exactly `fixedSize`
  // frames (adds that much latency, compensated like plugin latency).
  bool fixedBuffers = false;
  int fixedSize = 512;
  // Process maximum size buffers: one process call per engine block, notes
  // placed inside it by sample offset (off: the block is split at notes).
  bool maxBuffers = true;
  // Notify about rendering mode: the plugin learns about offline exports.
  bool notifyRender = true;
  // CLAP: links and automation reach modulatable parameters as
  // non-destructive modulation (the plugin keeps the song's value).
  bool modulation = false;
  // K-476 (Q3): the Modulation board's sources (LFO, Chaos, Random, Envelope) reach modulatable
  // parameters as non-destructive modulation (CLAP); links and automation stay as `modulation` says.
  bool boardModulation = true;
  // Open the generic parameter editor instead of the plugin's own interface.
  bool genericEditor = false;
  // K-144: how per-note pitch (slide notes, porta, bend lines) reaches the plugin.
  //   Auto: per-note tuning where the format has it (CLAP note expressions, VST3 tuning
  //         expression), otherwise pitch bend on the note's channel.
  //   Mpe:  every note on its own MIDI channel (2..16) with its own pitch bend (MPE).
  //   ChannelBend: pitch bend on the note's channel, even where the format tunes notes.
  //   Off:  notes keep their pitch (slides are ignored).
  enum NotePitch : int { PitchAuto = 0, PitchMpe = 1, PitchChannelBend = 2, PitchOff = 3 };
  int notePitch = PitchAuto;
  int mpeBendRange = 48;  // semitones of a full MPE bend (the MPE standard's default)
  // 0.7.8: where its own interface opens (EditorLayout.h kChoiceSetting / kChoiceInside / kChoiceOwnWindow).
  int window = 0;
  // GitHub #92: never left out while nothing comes in and the transport is stopped (a recorder, an
  // analyser): the engine calls it every block. Off: it rests like any silent plugin (GitHub #66).
  bool keepRunning = false;
  // K-477 H5 (R13): send the song's chord lane in the VST3 process context (off: for a plugin that
  // misreads the chord field).
  bool sendChords = true;
  bool operator==(const HostOptions& o) const {
    return fixedBuffers == o.fixedBuffers && fixedSize == o.fixedSize && maxBuffers == o.maxBuffers && notifyRender == o.notifyRender &&
           modulation == o.modulation && genericEditor == o.genericEditor && notePitch == o.notePitch && mpeBendRange == o.mpeBendRange &&
           window == o.window && keepRunning == o.keepRunning && sendChords == o.sendChords && boardModulation == o.boardModulation;
  }
  bool operator!=(const HostOptions& o) const { return !(*this == o); }
  // Options that need a new instance when they change.
  bool sameStructure(const HostOptions& o) const {
    return fixedBuffers == o.fixedBuffers && (!fixedBuffers || fixedSize == o.fixedSize) && maxBuffers == o.maxBuffers &&
           modulation == o.modulation && notePitch == o.notePitch && mpeBendRange == o.mpeBendRange && keepRunning == o.keepRunning &&
           boardModulation == o.boardModulation;
  }
};

struct PluginPrefs {
  std::vector<std::string> extraFolders;      // searched for every file-based format
  // K-13: search folders per format (PluginFolders.h). The user's own folders of each format id,
  // in the order added; folders switched off ("<format id>|<path>", "*|<path>" for an
  // extraFolders entry); formats whose Default entry (the OS's standard folders) is switched off.
  std::map<std::string, std::vector<std::string>> formatFolders;
  std::set<std::string> disabledFolders;
  std::set<std::string> noDefaultFolders;
  std::set<std::string> disabledFormats;      // format ids not scanned / not listed ("vst2", …)
  std::set<std::string> sandbox;              // hosted types that run in a child process
  // K-473: hosted types moved to a child process because they closed Gridline (the user can undo it:
  // keepInside then says to ask, never to move it again by itself), and types turned off after a
  // crash (not loaded: their placeholder keeps their state). Older builds ignore these keys.
  std::set<std::string> autoSandbox;
  std::set<std::string> keepInside;
  std::set<std::string> disabled;
  // K-437: hosted types kept off the internet (they run in the sandbox, restricted by the system,
  // sandbox/NetBlock.h), and whether plugins found from now on are added to them.
  std::set<std::string> netBlock;
  bool netBlockNew = false;
  std::set<std::string> favourites;           // plugin types (hosted or built-in)
  std::map<std::string, std::string> categories;  // plugin type → user category
  std::map<std::string, HostOptions> options;     // hosted type → processing options (non-default only)
  // J-147: the format the browser lists when a plugin is installed in several
  // ("" = the default order, PluginGroups.h), the types picked per plugin
  // instead, and whether the browser lists every format anyway.
  std::string preferredFormat;
  std::set<std::string> preferTypes;
  bool browserAllFormats = false;
  bool operator==(const PluginPrefs& o) const {
    return extraFolders == o.extraFolders && formatFolders == o.formatFolders && disabledFolders == o.disabledFolders &&
           noDefaultFolders == o.noDefaultFolders && disabledFormats == o.disabledFormats && sandbox == o.sandbox && netBlock == o.netBlock &&
           autoSandbox == o.autoSandbox && keepInside == o.keepInside && disabled == o.disabled &&
           netBlockNew == o.netBlockNew && favourites == o.favourites &&
           categories == o.categories && options == o.options && preferredFormat == o.preferredFormat && preferTypes == o.preferTypes &&
           browserAllFormats == o.browserAllFormats;
  }
};

// Loads <configDir>/plugin-manager.json (missing file: defaults).
void loadPluginPrefs(const std::string& configDir);
// K-13: child processes (scanner, sandbox): the parent's settings file, read only (never saved).
void loadPluginPrefsFile(const std::string& file);
// The settings file ("" before loadPluginPrefs), handed to child processes as --plugin-prefs <file>.
std::string pluginPrefsFile();
PluginPrefs pluginPrefs();
// Replaces the settings and saves them (when a config dir is known).
void setPluginPrefs(const PluginPrefs& p);
// True when the type runs out of process (also for every type while the
// environment variable GRIDLINE_SANDBOX_ALL is set, and whenever its internet access is blocked).
bool runsInSandbox(const std::string& type);
void setRunInSandbox(const std::string& type, bool on);
// K-473: moved to its own process after a crash (on), or back inside Gridline by the user (off: it is
// then kept inside, and a later crash asks first).
void setAutoSandbox(const std::string& type, bool on);
// K-473: turned off after a crash: Gridline does not load it (its placeholder keeps its settings).
bool pluginDisabled(const std::string& type);
void setPluginDisabled(const std::string& type, bool on);
// K-437: internet access of a hosted type. The saved choice (Blocked: in netBlock) and, for this run
// of Gridline only, "allowed until Gridline closes" on top of a blocked one (never saved).
enum class NetAccess { Allowed, Blocked, AllowedUntilClose };
NetAccess netAccess(const std::string& type);
// Whether the type's instances (and scans) are blocked now: saved as blocked and not allowed for this run.
bool blocksNetwork(const std::string& type);
// Sets several types at once (one save).
void setNetAccess(const std::vector<std::string>& types, NetAccess a);
// Types allowed until Gridline closes (this run).
std::set<std::string> netAllowedUntilClose();
// Forgets the run's allowances (as a restart does; tests).
void resetNetAllowedUntilClose();
// Scans: remembers the found types as known (<config>/plugin-known.json) and, when the "new plugins"
// default is Block, blocks the ones never found on this computer before (a rebuilt plugin cache
// does not make known plugins new).
void blockNewlyFound(const std::vector<std::string>& types);
// The first run with the known list (no file yet): the plugins already cached are known, not new.
void seedKnownPlugins(const std::vector<std::string>& types);
bool formatEnabled(const std::string& format);
// Processing options of a hosted type (defaults when never set).
HostOptions hostOptions(const std::string& type);
void setHostOptions(const std::string& type, const HostOptions& o);
// Increments whenever the settings change.
uint64_t pluginPrefsGeneration();

// K-16: the user's favourite plugins (types, built-in or hosted; one list per user,
// saved with the settings). setFavourite returns false when nothing changed.
bool isFavourite(const std::string& type);
bool setFavourite(const std::string& type, bool on);
// Favourites first, each part in its own order (stable). `typeOf(item)` gives the type.
template <class T, class TypeOf>
void favouritesFirst(std::vector<T>& items, const std::set<std::string>& favourites, TypeOf typeOf) {
  std::stable_partition(items.begin(), items.end(), [&](const T& x) { return favourites.count(typeOf(x)) > 0; });
}

}  // namespace gl::host
