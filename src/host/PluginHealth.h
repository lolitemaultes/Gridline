// Gridline K-473: what this computer knows about installed plugins that brought Gridline down, and
// what to do about one at the next start.
//
// A crash or freeze report names the plugin it happened in (core/Crash.h PluginScope and "plugin
// module" lines). At the next start every report not looked at yet is read here: the event goes into
// <config>/plugin-health.json, and a plugin certainly to blame moves to its own process (PluginPrefs
// autoSandbox), or the user is asked first where moving it would take something away (its own window
// on a system that cannot show it from another process, ARA editing), where the blame is not certain
// (a file several plugins share), and for freezes. Gridline's own plugins and a Gridline that runs
// inside another program are never moved. Per computer: nothing here travels with a project or to
// the people in a collaboration.
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "../core/Crash.h"

namespace gl::host::health {

// ---- the decision (pure, tested on its own) ----
enum class Signal {
  None,          // the report names no plugin
  Certain,       // "plugin:" line: Gridline was calling it on the thread that failed
  SingleModule,  // the stack starts in the module of exactly one plugin
  MultiModule,   // ... of a module several plugins share
  ModuleName,    // an older report without plugin lines: a module's file name matches plugins' files
};
enum class Action { Nothing, Auto, Ask };
enum class AskWhy { None, Freeze, Shared, Unsure, Ara, NoOwnWindow, KeptInside };
struct Facts {
  bool builtIn = false;         // gl.* (a crash in one is Gridline's)
  bool embedded = false;        // Gridline runs inside another program
  bool inOwnProcess = false;    // already in the sandbox or the 32-bit bridge
  bool ara = false;
  bool keepInside = false;      // the user moved it back inside Gridline before
  bool disabled = false;        // turned off already
  bool ownWindowFromSandbox = true;  // this system shows its own window from another process
  bool freeze = false;          // the report is a freeze, not a crash
};
Action decide(Signal s, const Facts& f, AskWhy* why = nullptr);
// macOS (own window, docked bar) and Linux (embedded): yes; Windows and the BSDs: no.
bool ownWindowFromSandbox();

// ---- the record ----
struct Event {
  int64_t time = 0;
  std::string kind;    // crash, freeze
  std::string what;    // pluginCallWord, "" when only its module was known
  std::string report;  // the report's file name
  std::string pluginVersion, gridlineVersion;
  bool inOwnProcess = false;
};
struct Record {
  std::string name;
  std::vector<Event> events;  // newest last; 20 at most, 90 days
  int64_t movedSince = 0;     // moved to its own process automatically (0: not)
  std::string movedVersion;   // the plugin's version then
  std::string movedWhat;
  std::string updateAsked;    // K-473 S6: the version it was asked about after an update (asked once)
};
// Loads <configDir>/plugin-health.json ("" : memory only, tests).
void load(const std::string& configDir);
Record record(const std::string& type);
std::map<std::string, Record> records();
void addEvent(const std::string& type, const std::string& name, const Event& e);
void noteMoved(const std::string& type, const std::string& version, const std::string& what);
// The user moved it back inside: the "moved" mark goes, the events stay.
void clearMoved(const std::string& type);
// How many crashes of this plugin this session saw in its own process (S6 offers to turn it off).
int sessionCrashes(const std::string& type);
void noteSessionCrash(const std::string& type);

// ---- K-473 S6: repeat crashes in its own process, and updates ----
// Crashes in its own process this session from which the reload notice also offers to turn it off.
inline constexpr int kTurnOffAfter = 3;
// Its own process ended: a "sandbox-crash" event (it did not close Gridline, so it is not counted as
// one) and one more session crash. Returns this session's count. Gridline's own plugins: nothing.
int noteSandboxCrash(const std::string& type, const std::string& name, const std::string& pluginVersion, const std::string& what);
// The reload notice offers "Turn it off for now" (never done by itself).
bool offerTurnOff(const std::string& type);
// A plugin moved to its own process after a crash, since updated: ask once whether to try it inside
// Gridline again. True when it was moved with a known version, the installed version is another one
// and that version was not asked about yet.
bool offerTryInside(const Record& r, const std::string& installedVersion);
void noteUpdateAsked(const std::string& type, const std::string& version);

// ---- at the start ----
struct Decision {
  std::vector<std::string> types;  // one, or the several sharing a module
  std::string name;                // the first type's plugin name
  Action action = Action::Nothing;
  AskWhy why = AskWhy::None;
  crash::PluginCall what = crash::PluginCall::None;
  std::string kind;  // crash, freeze
  int64_t time = 0;
};
// Reads the reports in <configDir>/crash-reports not seen here before (each report once, whether or
// not the crash pop-up showed it), records them and applies the automatic moves. Returns what to tell
// or ask the user. `embedded`: Gridline runs inside another program (nothing is decided).
std::vector<Decision> processReports(const std::string& configDir, bool embedded);
// The same for one report's text (tests).
Decision decideReport(const std::string& text, const std::string& kind, bool embedded);
// Applies a decision's moves (Auto) and records the events; processReports does it for each report.
void applyDecision(const Decision& d, const std::string& reportName);

// Old reports without plugin lines: the plugins whose binary has this file name (registered classes).
std::vector<std::string> typesForModuleName(const std::string& moduleName);
// Plain words for what it was doing ("processing audio").
const char* doingWords(crash::PluginCall what);
// The crash window's sentence about the plugin a report names ("" when it names none), translated:
// "It happened inside the plugin Example Synth (CLAP), while processing audio."
std::string blameSentence(const std::string& reportText);

}  // namespace gl::host::health
