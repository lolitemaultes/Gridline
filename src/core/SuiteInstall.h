// Gridline - Gridline Suite and Suite Mini plugins for other music programs (J-131, K-484).
//
// Gridline carries no plugin files. The plugins a person ticks are downloaded from the release of
// this version, one file per plugin and format straight out of the release's zips
// (core/SuiteDownload.h), into this user's plug-in folders, in a folder named after the suite:
//   macOS     ~/Library/Audio/Plug-Ins/{VST3,CLAP}/<suite>/ and Components/Gridline <plugin>.component
//   Windows   %LOCALAPPDATA%\Programs\Common\{VST3,CLAP}\<suite> (a folder)
//   Linux/BSD ~/.vst3/<suite>/, ~/.clap/<suite>/
// A receipt in Gridline's settings folder (suite-installed.txt) lists every file put there with the
// version it came from and a fingerprint of what it holds, so an updated Gridline brings the same
// plugins to its version and Remove deletes exactly them, never a file it cannot prove is its own. Plugins a package or a system-wide installer put into folders hosts scan
// (/usr/lib/vst3/<suite>, Common Files, /Library/Audio/Plug-Ins) are never touched: such a suite
// needs nothing. An older Gridline copied each suite whole, one file per format ("Gridline
// Suite.vst3"): such a copy in this user's folders would show every plugin twice next to the new
// files, so an install sets it aside as <name>.gridline-old (listed in suite-backups.txt), never
// deleting it.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>
#include "SuiteDownload.h"
#include "Update.h"
#include "UpdateVerify.h"

namespace gl::suite {

// ---- where things are
struct Places {
  std::string vst3, clap, au;  // this user's plug-in folders (au: macOS only)
  std::vector<std::string> systemVst3, systemClap, systemAu;
  std::string receipt;  // suite-installed.txt
  std::string backups;  // suite-backups.txt: the older one-file copies set aside
  std::string temp;     // where downloads are unpacked and checked first
};
// This computer's. Tests: GRIDLINE_SUITE_SYSTEM_DIRS (path list) replaces the system folders.
Places places();
// The per-user plug-in folders of this system (VST3, CLAP, AU on macOS).
std::vector<std::pair<std::string, std::string>> userPluginFolders();

// ---- the receipt: one line per placed plugin file
struct Placed {
  std::string version;  // the Gridline version it came from ("0.8.0")
  std::string suite;    // "gridline" or "mini"
  std::string type;     // "gl.plasma"
  std::string format;   // "vst3", "clap", "component"
  std::string path;     // the file or bundle
  std::string fingerprint{};  // what it held when it was placed (download::fingerprintOf); "-": not known
};
// `damaged`: the receipt is there but not whole (a line cut off or unreadable, its end missing).
std::vector<Placed> readReceipt(const std::string& path, bool* damaged = nullptr);
// Written aside, then swapped in.
bool writeReceipt(const std::string& path, const std::vector<Placed>& items, std::string* err = nullptr);

// ---- the state of one suite for this user
enum class InstallState {
  NotInstalled,     // none of its plugins installed by Gridline
  Outdated,         // installed from another Gridline version
  Installed,        // installed, this version
  SystemInstalled,  // nothing of ours, but a package or a system-wide installer put it where hosts look
};
const char* stateName(InstallState s);
struct InstallStatus {
  std::string suite;  // "gridline"
  std::string name;   // "Gridline Suite"
  InstallState state = InstallState::NotInstalled;
  bool receiptDamaged = false;           // the receipt (of every suite) is not whole
  std::vector<std::string> unlisted;     // in the suite's folders but on no list: there is none, or a damaged one was replaced
  std::vector<Placed> placed;            // its receipt lines whose file is there
  int missing = 0;                       // its other lines: files deleted by hand count as removed, and are not downloaded again
  std::vector<std::string> system;       // its plugin files in the system folders
  std::vector<std::string> oldBundles;   // older one-file copies in this user's folders
};
InstallStatus installStatus(const std::string& suiteId, const Places& at = places(), const std::string& version = std::string());

// What Gridline does at start-up. "suite.install" holds the answer to its question: "ask" (its
// starting value; "" from older files: not answered yet), "yes" (installed something: keep it at this
// version), "no" (said no). Installed copies from another version are brought to this one whatever the
// answer; nothing is ever downloaded that the person did not tick (a "yes" with nothing installed
// downloads nothing).
enum class StartupAction { None, Ask, Update };
StartupAction startupAction(const std::vector<InstallStatus>& suites, const std::string& pref);

// ---- installing
struct Choice {
  std::string suite;   // "gridline" or "mini"
  std::string type;    // "gl.plasma"
  std::string format;  // "vst3", "clap", "component"
};
struct Net {
  update::Fetcher fetch;            // the release and its lists
  download::RangeFetcher range;     // the plugin files' bytes
  std::vector<update::MinisignKey> keys = update::releaseKeys();
};
struct Outcome {
  bool ok = false;
  std::string error;  // English, one line, names the plugin when one failed
  std::vector<std::string> installed, removed, setAside;
  std::vector<std::string> kept;  // remove: files on the receipt that are not the ones Gridline put there, left alone
  uint64_t bytes = 0;
};
// The release of `version` (its tag v<version>); "" with `err` when there is none (a build of a
// version that was never released, or no network).
bool findRelease(const update::Fetcher& fetch, const std::string& version, update::Release& out, std::string* err);
// Downloads and installs `picks` from the release of `version` ("" = this Gridline's), sets aside
// the older one-file copies of those suites, and records them in the receipt. A file already in a
// plugin's place is replaced only when the receipt proves it is Gridline's; any other is set aside too
// (`setAside` names it).
Outcome install(const Net& net, const std::vector<Choice>& picks, const Places& at = places(), const download::Options& opt = {},
                const std::string& version = std::string());
// What an install that was ended half-way left beside the plugins (download::kNewPrefix, kOldSuffix): an older plugin
// goes back into its place when nothing is there, the rest is removed; a new one only after an hour (another Gridline
// may be installing). At start-up and before every install. Only names Gridline gives, only in its own folders and,
// for Audio Units, straight in Components.
void tidy(const Places& at = places());
// Brings every receipt entry from another version to `version`; not one whose file was deleted by hand.
Outcome update(const Net& net, const Places& at = places(), const download::Options& opt = {}, const std::string& version = std::string());
// Removes the receipt's files of `which` (empty: all of them) and their receipt lines. Only a file the
// receipt proves to be Gridline's is deleted: <plug-in folder>/<download::placeIn()>, still holding
// exactly what Gridline put there. Any other is left and listed in `kept`. With a damaged or missing
// receipt nothing is deleted: `error` is kReceiptDamaged or kReceiptMissing.
inline constexpr const char* kReceiptDamaged =
    "Gridline's list of the plugins it installed is damaged, so it removed nothing. Delete the plugins yourself in the plug-in folder.";
inline constexpr const char* kReceiptMissing =
    "Gridline has no list of installed plugins, so it removed nothing. Delete the plugins yourself in the plug-in folder.";
Outcome remove(const std::vector<Choice>& which, const Places& at = places());
// What the picker's Apply does: installs `add`, then removes `drop`. When the install fails nothing is
// removed; without anything to add no network is needed.
Outcome change(const Net& net, const std::vector<Choice>& add, const std::vector<Choice>& drop, const Places& at = places(),
               const download::Options& opt = {}, const std::string& version = std::string());

// ---- what the app's picker and Settings show (kept here so tests reach it without the UI)
// Every count is of plugins (one plugin = one tick, whatever its formats), never of files.
namespace pick {
struct Row {
  std::string suite, type, name, category;
  bool instrument = false;
};
// One header of the list: a suite's instruments or effects of one category, and its rows.
struct Group {
  std::string suite;
  bool instrument = false;
  std::string category;
  std::vector<size_t> rows;  // indices into the rows
};
std::vector<Row> rows();                              // every plugin of every suite, in catalogue order
std::vector<Group> groups(const std::vector<Row>& rows);  // as the picker lists them
std::vector<std::string> formatsHere();               // "vst3", "clap" (+ "component" on macOS), in that order
const char* formatTitle(const std::string& format);  // "VST3", "CLAP", "Audio Unit"
std::string megabytes(uint64_t bytes);                // "137 MB", "8.4 MB"
// The picker's running count: "4 of 160 plugins · 137 MB" (the size once known, with a format and a tick).
std::string countLine(int picked, int total, uint64_t bytes, bool sized);
// A suite's state in Settings: "none installed", "4 of 125 plugins installed (VST3, CLAP)", ...
std::string statusText(const InstallStatus& st);
// The line under them when Gridline cannot remove plugins that are there (a damaged receipt, or none);
// "" otherwise. With `folder`: the suite's plug-in folder to show for it.
std::string leftText(const std::vector<InstallStatus>& suites, const Places& at, std::string* folder);
// What Remove says about the files it left alone (Outcome::kept).
std::string keptText(int n);
// What an install set aside, under the names the files had ("" none): "Gridline had not installed these
// files, so it kept them with .gridline-old added to the name: Plasma.clap, Reverb.vst3 and 2 more". `folder`: the first one's.
std::string asideText(const std::vector<std::string>& setAside, std::string* folder);
// The same for the short message at the end of an install.
std::string asideCount(int n);
}  // namespace pick

}  // namespace gl::suite
