// Gridline - K-484: Gridline Suite and Suite Mini plugins for other music programs, downloaded one
// plugin at a time. The app carries no plugin files: each plugin is its own file per format in the
// release's all-plugins zips, and only the files of the plugins a person ticks are downloaded, with
// HTTP byte ranges, straight out of those zips.
//
// Trust: the release's Gridline-<version>-downloads.json lists every file inside the zips (path,
// size, SHA-256). The list is checked against SHA256SUMS (signed when this build carries a release
// key) before it is used, and every downloaded file against the list before anything is put in a
// plug-in folder. The zip itself is read as hostile input: only names the list knows, inside the
// plugin's own folder, no links, stored or deflated, sizes that match the list, and never more bytes
// than the ticked plugins need (a server that ignores byte ranges stops the download).
//
// The network is injected (update::Fetcher for the two lists, RangeFetcher for the bytes), so the
// tests run offline; host/net/Http gives the real ones.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "RemoteFs.h"
#include "Update.h"
#include "UpdateVerify.h"

namespace gl::suite::download {

// ---- the release's list of files inside the all-plugins zips
struct Member {
  std::string path;  // inside the zip, '/' separators
  uint64_t size = 0;
  std::string sha256;  // lower-case hex
};
struct Archive {
  std::string name;     // the release file ("Gridline-Suite-0.8.0-linux-x86_64-clap.zip")
  std::string url;      // its download address
  std::string product;  // "suite" or "mini"
  std::string system;   // "macos", "windows-x64", "linux-x86_64", "freebsd-x86_64", or a family ("linux") for one zip per family
  std::string format;   // "vst3", "clap", "au", or "" (every format)
  uint64_t size = 0;
  std::vector<Member> members;
};
// Reads Gridline-<version>-downloads.json: the plugin zips with their files (other entries are skipped).
// `release` gives each zip's download address. False with `err` on a list that is not one.
bool parseList(const std::string& json, const update::Release& release, std::vector<Archive>& out, std::string* err);

// The release list's product of a suite id: "gridline" -> "suite", "mini" -> "mini".
inline std::string productOf(const std::string& suiteId) { return suiteId == "gridline" ? std::string("suite") : suiteId; }

// ---- where a plugin's files are for this computer
struct Machine {
  std::string family;  // "macos", "windows", "linux", "bsd"
  std::string label;   // "" (macOS), "x64" / "arm64" (Windows), "x86_64" / "aarch64" (Linux), "freebsd-x86_64" (BSD)
  std::string binDir;  // a VST3 bundle's binary folder here: "x86_64-linux" (the BSDs too), "arm64-win", "MacOS"
};
Machine machineFor(const update::Target& t);
// The formats this computer's plug-in folders take: vst3, clap (and au on macOS).
std::vector<std::string> formatsFor(const Machine& m);
// The zip of `product` that holds `fmt` ("vst3", "clap", "component") for this computer, or nullptr. A
// format can be split over several zips (macOS: instruments and effects): the one with `root` in it
// (pluginRoot below), else the first.
const Archive* archiveFor(const std::vector<Archive>& list, const std::string& product, const Machine& m, const std::string& fmt,
                          const std::string& root);
// Inside that zip, the top of one plugin's file of `fmt`: "<suite>/VST3/<suite>/Plasma.vst3",
// "<suite>/CLAP/x86_64/<suite>/Plasma.clap", "<suite>/freebsd-x86_64/CLAP/<suite>/Plasma.clap".
std::string pluginRoot(const std::string& suiteName, const Machine& m, const std::string& fmt, const std::string& file);
// Where that file goes in the format's plug-in folder: "<suite>/Plasma.vst3"; an Audio Unit directly in
// Components, "Gridline Plasma.component", because macOS does not look inside its folders (tried on CI
// Macs: tools/ci/check-au-folder.sh). As mac_target in tools/release/suite-installer.py.
std::string placeIn(const std::string& suiteName, const std::string& fmt, const std::string& file);
// The list's files of that plugin (a bundle: every file below it, without other processors' binaries).
std::vector<const Member*> pluginMembers(const Archive& a, const std::string& root, const Machine& m);

// ---- byte ranges
struct RangeAnswer {
  int status = 0;             // 206 for the part asked for; anything else stops the download
  std::vector<uint8_t> body;  // the bytes
  uint64_t first = 0;         // where they start (from Content-Range)
  uint64_t total = 0;         // the file's size (from Content-Range; 0 = not said)
  std::string error;          // transport error
  bool offline = false;
};
// GET `url` with "Range: bytes=<offset>-<offset + length - 1>". The real one never takes in more
// than `length` bytes and some slack, whatever the server sends.
using RangeFetcher = std::function<RangeAnswer(const std::string& url, uint64_t offset, uint64_t length)>;

// A zip on the web read through byte ranges, with a limit on the bytes it may fetch in all. Reads
// inside a hinted region (an entry about to be unpacked) come in a few large requests; other reads
// fetch just what they ask for.
class RangeSource : public remotefs::ByteSource {
 public:
  RangeSource(std::string url, uint64_t size, RangeFetcher fetch, const std::atomic<bool>* cancel = nullptr);
  int64_t size() const override { return static_cast<int64_t>(size_); }
  int64_t readAt(uint64_t offset, void* out, size_t n, std::string* err) override;
  void allow(uint64_t moreBytes) { budget_ += moreBytes; }  // the limit grows as the work is known
  void hint(uint64_t offset, uint64_t length);              // a region read next, in full
  uint64_t fetched() const { return fetched_; }
  int requests() const { return requests_; }
  // Why the last request failed ("" when none did): the zip reader words a failed read as a damaged file.
  const std::string& failure() const { return failure_; }
  std::function<void(uint64_t bytes)> onBytes;

 private:
  bool fill(uint64_t offset, uint64_t length, std::string* err);
  bool request(uint64_t offset, uint64_t length, std::string* err);
  std::string url_, failure_;
  uint64_t size_ = 0, budget_ = 0, fetched_ = 0;
  int requests_ = 0;
  RangeFetcher fetch_;
  const std::atomic<bool>* cancel_ = nullptr;
  uint64_t cacheAt_ = 0;
  std::vector<uint8_t> cache_;
  uint64_t hintAt_ = 0, hintLen_ = 0;
};
// The most a request may take (a hinted region larger than this comes in several).
inline constexpr uint64_t kRangeChunk = 8ull << 20;

// ---- installing
struct Pick {
  std::string product;    // "suite" or "mini"
  std::string suiteName;  // "Gridline Suite"
  std::string type;       // "gl.plasma"
  std::string name;       // "Plasma" (for messages)
  std::string file;       // "Plasma"
  std::string format;     // "vst3", "clap", "component"
};
struct Folders {
  std::string vst3, clap, au;  // this user's plug-in folders; each plugin goes to <folder>/<placeIn()>
  std::string temp;            // where files are unpacked and checked first (emptied; "" = the system's temporary folder)
};
struct Progress {
  uint64_t done = 0, total = 0;  // bytes
  std::string current;           // the plugin being downloaded ("Plasma (CLAP)")
};
struct Options {
  const std::atomic<bool>* cancel = nullptr;
  std::function<void(const Progress&)> progress;  // from the calling (worker) thread
  // Called right before each plugin moves into place (its pick's index, that path): what is there already
  // is replaced, unless this moves it away. False with `err` stops the install there.
  std::function<bool(size_t pick, const std::string& path, std::string* err)> placing;
  // Called when that move failed and the place is as `placing` left it: puts back what it moved away.
  std::function<void(size_t pick, const std::string& path)> notPlaced;
  // Called right after each plugin is in place (the index of its pick, its path, its fingerprint);
  // false with `err` stops the install there.
  std::function<bool(size_t pick, const std::string& path, const std::string& fingerprint, std::string* err)> placed;
};
// The names an install uses beside a plugin's place for a moment: the new one before it is renamed into place
// (".gridline-new-Plasma-clap") and the one it replaces ("Plasma.clap.gridline-replaced"). Either can stay behind when
// the program ends right then.
inline constexpr const char* kNewPrefix = ".gridline-new-";
inline constexpr const char* kOldSuffix = ".gridline-replaced";
// A "...gridline-replaced" that stayed behind: back into its place when nothing is there, else removed.
void settleReplaced(const std::string& replaced);
// What a placed plugin file or bundle holds, as one SHA-256: of a line "<path inside it> <SHA-256>" per
// file, in path order (a single file: one line with an empty path). An install knows it from the
// release's list; fingerprintOf reads the files. "" when it cannot be read or holds a link or anything
// but files and folders (macOS's .DS_Store notes do not count).
std::string fingerprintOf(const std::string& path);
struct Result {
  bool ok = false;
  std::string error;                   // English, one line; names the plugin that failed
  std::string failed;                  // that plugin ("Plasma (CLAP)"), "" when none
  std::vector<std::string> installed;  // the placed files and bundles
  uint64_t downloaded = 0;             // bytes fetched in all
  int requests = 0;
};
// Downloads and installs `picks` from `list` into `to`. Each zip's directory is read, then only the
// picked plugins' entries; each file is unpacked into a hidden folder beside its destination,
// checked against the list, and only then moved into place (replacing an older copy of that plugin).
// A failure leaves no partial file behind and names the plugin.
Result install(const std::vector<Archive>& list, const std::vector<Pick>& picks, const Machine& m, const Folders& to, const RangeFetcher& fetch,
               const Options& opt = {});

// ---- the release's lists
struct ListResult {
  bool ok = false;
  std::vector<Archive> archives;
  std::string error;
};
// Fetches SHA256SUMS (and its signature when `keys` is not empty), then downloads.json, checks the
// latter against the former and reads it.
ListResult fetchList(const update::Fetcher& fetch, const update::Release& release, const std::vector<update::MinisignKey>& keys);

}  // namespace gl::suite::download
