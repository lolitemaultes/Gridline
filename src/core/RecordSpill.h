// Gridline - K-472 V7: recording spill. A recording in progress lives in memory until Stop (RecordedTake), so a
// crash during a long take would lose all of it. While a recording runs, every take also streams, about once a
// second, into its own WAV file in the project's versions store:
//
//   <store>/recording/<session id>/<n>-<take>.wav   the audio so far (its header patched after each spill)
//   <store>/recording/<session id>/<n>-<take>.json  where the take was recorded (track, start, pass, punches)
//   <config>/recovery/<session id>.recording        names that folder and the project (the next start reads it)
//
// The interface thread only copies the new frames (Spiller::feed); a worker converts, writes, syncs and patches the
// header, so a slow drive never holds up a frame. Each file is created under a unique temp name, synced, renamed and
// its folder synced; each spill writes the frames, syncs, then patches the header and syncs again, so the header never
// counts a frame that is not on the disk: after a crash a take reads back sample-exact up to its last spill.
// Before each write the drive must keep 2 GB free, or 5 % of its size when that is more, after twice the bytes to
// write. A full disk, a quota or a failed write stops the spill for the rest of the recording (one reason, said once);
// the recording itself goes on in memory as always. A normal Stop removes the spill once the takes are safely in the
// project's recording folder. GRIDLINE_DEV_WRITE_FAIL counts each spill write as one synced write (Project.h).
#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace gl::recspill {

// Where and how a take was recorded (what Stop needs to place it).
struct TakeInfo {
  uint64_t mixer = 0;  // the armed mixer track's id
  double startTick = 0;
  int pass = 0;
  int channels = 2;  // 1 or 2, as Stop writes the take
  double sampleRate = 44100;
  int bits = 32;  // 32 = float, 24 / 16 = PCM
  std::string name;  // the clip's name when it was recorded
  bool punchIn = false, punchOut = false;
  double punchInTick = -1, punchOutTick = -1;
  int64_t padBefore = 0, padAfter = 0;
  bool done = false;  // the take was closed (its last frames are in the file)
};
std::string infoText(const TakeInfo& t);
bool parseInfo(const std::string& text, TakeInfo& out);

int64_t bytesPerSecond(int channels, double sampleRate, int bits);
// FNV-1a over the frames' float bit patterns, interleaved as the file holds them (mono: L only); `seed` continues a
// running hash (kHashSeed to start).
constexpr uint64_t kHashSeed = 1469598103934665603ull;
uint64_t hashFrames(const float* L, const float* R, int64_t frames, int channels, uint64_t seed);

// One take's WAV file, written as it grows. Not thread-safe: one owner.
class TakeFile {
 public:
  TakeFile() = default;
  TakeFile(const TakeFile&) = delete;
  TakeFile& operator=(const TakeFile&) = delete;
  ~TakeFile();
  // The file with no frames yet (and its info next to it), under a unique temp name, synced, renamed, folder synced.
  bool create(const std::string& wavPath, const TakeInfo& info, int* errnum, std::string* err);
  // Frames at the end, held until flush (converted to the file's format). R is ignored for one channel.
  void add(const float* L, const float* R, int64_t frames);
  int64_t pendingBytes() const { return static_cast<int64_t>(pending_.size()); }
  // The frames added since the last flush: written and synced, then the header counts them and is synced.
  bool flush(int* errnum, std::string* err);
  bool append(const float* L, const float* R, int64_t frames, int* errnum, std::string* err);  // add + flush
  // The info again (the take closed: its punch pads), synced.
  bool rewriteInfo(const TakeInfo& info, int* errnum, std::string* err);
  int64_t frames() const { return frames_; }
  void assumeFrames(int64_t n) { frames_ = n; }  // (tests) as if n frames were in the file: the next ones go behind them
  const std::string& path() const { return path_; }
  void close();

 private:
  std::FILE* f_ = nullptr;
  std::string path_;
  TakeInfo info_;
  int64_t frames_ = 0, pendingFrames_ = 0;
  std::vector<uint8_t> pending_;
};
std::string infoPathOf(const std::string& wavPath);

// Free space of the drive holding `dir` (its nearest existing folder). -1 when unknown.
struct Space {
  int64_t available = -1, capacity = -1;
};
Space spaceOf(const std::string& dir);
void setSpaceProbeForTests(std::function<Space(const std::string&)> probe);
// What a spill leaves free: 2 GB, or 5 % of the drive when that is more.
int64_t floorBytes(const Space& s);
// Room to write `bytes`: twice that, above the floor (an unknown drive has room).
bool roomFor(const Space& s, int64_t bytes);
// Why there is no room, in numbers: "free space below the floor: 13.52 GB < 13.53 GB" (free, and the floor plus twice
// the write).
std::string noRoomWhy(const Space& s, int64_t bytes);

// K-472 V9: the committed takes' files are on the disk (synced) before their spill may go. False, `why` naming the
// first file, when one is not (it cannot be opened, or the system says its bytes were lost).
bool committedOnDisk(const std::vector<std::string>& files, std::string* why);

// The pointer file in the recovery folder.
struct Pointer {
  std::string dir, project;
};
std::string pointerText(const Pointer& p);
bool readPointer(const std::string& path, Pointer& out);
// A spill folder a pointer may name: ".../recording/<sid>" (anything else is never removed).
bool isSpillFolder(const std::string& dir, const std::string& sessionId);
// Removes a spill folder and the pointer naming it (after the checks above); syncs the parent.
void removeSpill(const std::string& pointerPath, const std::string& sessionId);

// The worker. UI thread: start, feed, endBatch, finish; the worker writes.
class Spiller {
 public:
  Spiller();
  ~Spiller();
  // A recording starts spilling into `dir` (created and synced), its files named "<run>-<take>". `pointer`: written
  // synced, names the folder and `project`. False when the drive has no room for `expectedBytes` (`why` says so) or
  // the folder cannot be made.
  bool start(const std::string& dir, const std::string& pointer, const std::string& project, int run, int64_t expectedBytes,
             std::string* why);
  bool active() const { return active_; }
  // Frames of take `take` after those fed before (R empty for one channel), any number of times a second (each frame:
  // the copy stays small). The first feed creates the file; `info` again with done set rewrites its info.
  void feed(int take, const TakeInfo& info, std::vector<float> L, std::vector<float> R);
  // The feeds since the last batch are one spill.
  void endBatch();
  // Spills written and synced (whole batches).
  int64_t spills() const { return spills_.load(); }
  // Frames fed so far and, with hashing on (tests: it costs the interface thread), their running hash.
  void setHashing(bool on) { hashing_ = on; }
  int64_t fedFrames(int take) const;
  uint64_t fedHash(int take) const;
  // The spill stopped for good: true once, with why (the disk is full, a quota, a failed write).
  bool stopped() const { return stopped_.load(); }
  int stopErrno() const { return stopErrno_.load(); }
  std::string stopReason() const;
  // Until everything fed is written (tests, perf).
  void wait();
  // Ends this recording's spill: its files (and, when the folder is left empty, the folder and the pointer) removed,
  // or kept for a later recovery.
  void finish(bool remove);
  // Worker time of the slowest batch and the total (seconds).
  double worstBatchSeconds() const { return worstBatch_.load(); }

 private:
  struct Job {
    int take = 0;
    TakeInfo info;
    std::vector<float> L, R;
    bool batchEnd = false;
  };
  struct Fed {
    int64_t frames = 0;
    uint64_t hash = kHashSeed;
    bool infoDone = false;
  };
  void run();
  void stopWith(int errnum, const std::string& why);
  static std::string fileOf(const std::string& dir, int run, int take);

  std::thread worker_;
  mutable std::mutex mu_;
  std::condition_variable cv_, idle_;
  std::deque<Job> q_;
  bool quit_ = false, busy_ = false;
  std::map<int, std::unique_ptr<TakeFile>> files_;  // worker
  std::map<int, TakeInfo> closedInfo_;  // worker: infos to rewrite at the next spill
  std::map<int, Fed> fed_;  // UI thread
  std::string dir_, pointer_;
  int run_ = 0;
  bool active_ = false, hashing_ = false;
  std::atomic<int64_t> spills_{0};
  std::atomic<bool> stopped_{false};
  std::atomic<int> stopErrno_{0};
  std::atomic<double> worstBatch_{0};
  std::string reason_;  // under mu_
  double batchSeconds_ = 0;  // worker
};

// Reading a spill folder back (after a crash).
struct Take {
  TakeInfo info;
  std::string file;
  std::vector<float> L, R;  // R empty for one channel
  int64_t frames() const { return static_cast<int64_t>(L.size()); }
};
// Every take in `dir`, in file order (run, then take). Frames up to each header's count (the last spill).
std::vector<Take> readFolder(const std::string& dir, std::string* err = nullptr);
// How many takes a folder holds (no audio read).
int countTakes(const std::string& dir);
// Their names (as the clips were to be named), in file order (no audio read).
std::vector<std::string> takeNames(const std::string& dir);

}  // namespace gl::recspill
