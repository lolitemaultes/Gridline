// Gridline — audio sample data and loading (WAV, FLAC, MP3, Ogg Vorbis, WavPack, AAC / Apple Lossless,
// CAF, sliced loops) with a cache.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace gl {

// Right channel of a Sample (J-30): its own data, or — mono and dual-mono
// files — the sample's left channel itself, so mono material is stored once.
// Reads behave like a const std::vector<float>; writes (non-const access)
// first give the channel its own copy.
class SampleRight {
 public:
  using value_type = float;
  const std::vector<float>& vec() const { return alias_ ? *alias_ : own_; }
  operator const std::vector<float>&() const { return vec(); }
  size_t size() const { return vec().size(); }
  bool empty() const { return vec().empty(); }
  const float* data() const { return vec().data(); }
  const float& operator[](size_t i) const { return vec()[i]; }
  std::vector<float>::const_iterator begin() const { return vec().begin(); }
  std::vector<float>::const_iterator end() const { return vec().end(); }
  // The channel's own storage (copies the left channel when it was shared).
  std::vector<float>& mut() {
    if (alias_) {
      own_ = *alias_;
      alias_ = nullptr;
    }
    return own_;
  }
  float& operator[](size_t i) { return mut()[i]; }
  float* data() { return mut().data(); }
  void resize(size_t n) { mut().resize(n); }
  void resize(size_t n, float v) { mut().resize(n, v); }
  void assign(size_t n, float v) {
    alias_ = nullptr;
    own_.assign(n, v);
  }
  template <class It>
  void assign(It a, It b) {
    alias_ = nullptr;
    own_.assign(a, b);
  }
  void swap(std::vector<float>& v) { mut().swap(v); }
  SampleRight& operator=(const std::vector<float>& v) {
    alias_ = nullptr;
    own_ = v;
    return *this;
  }
  SampleRight& operator=(std::vector<float>&& v) {
    alias_ = nullptr;
    own_ = std::move(v);
    return *this;
  }
  bool shared() const { return alias_ != nullptr; }

 private:
  friend struct Sample;
  std::vector<float> own_;
  const std::vector<float>* alias_ = nullptr;  // the owning Sample's left channel
};
inline bool operator==(const std::vector<float>& a, const SampleRight& b) { return &a == &b.vec() || a == b.vec(); }
inline bool operator!=(const std::vector<float>& a, const SampleRight& b) { return !(a == b); }

struct Sample {
  std::string path;
  double sampleRate = 44100.0;
  // K-547, K-480 Q6: the channels of the file it was read from (0: not read from a file). mono() is how it is
  // kept: a stereo file whose two sides are identical keeps one copy too, but it is a stereo file.
  int fileChannels = 0;
  std::vector<float> left;  // equal length; mono files share the left channel (setMono)
  SampleRight right;
  size_t frames() const { return left.size(); }
  double seconds() const { return sampleRate > 0 ? static_cast<double>(frames()) / sampleRate : 0.0; }
  // The right channel becomes the left one (no second copy). Call once the left
  // channel holds its final data; writing the right channel later splits them.
  void setMono() {
    right.own_.clear();
    right.own_.shrink_to_fit();
    right.alias_ = &left;
  }
  bool mono() const { return right.shared(); }
  // What to call it: one channel only when its file had one (or, made in memory, it keeps one).
  bool monoFile() const { return fileChannels > 0 ? fileChannels == 1 : mono(); }
  // A stereo file whose two sides are identical (kept as one copy).
  bool identicalSides() const { return fileChannels >= 2 && mono(); }

  Sample() = default;
  Sample(const Sample& o) : path(o.path), sampleRate(o.sampleRate), fileChannels(o.fileChannels), left(o.left), right(o.right) { rebind(o); }
  Sample(Sample&& o) noexcept : path(std::move(o.path)), sampleRate(o.sampleRate), fileChannels(o.fileChannels), left(std::move(o.left)), right(std::move(o.right)) {
    rebind(o);
  }
  Sample& operator=(const Sample& o) {
    if (this != &o) {
      path = o.path, sampleRate = o.sampleRate, fileChannels = o.fileChannels, left = o.left, right = o.right;
      rebind(o);
    }
    return *this;
  }
  Sample& operator=(Sample&& o) noexcept {
    if (this != &o) {
      path = std::move(o.path), sampleRate = o.sampleRate, fileChannels = o.fileChannels, left = std::move(o.left), right = std::move(o.right);
      rebind(o);
    }
    return *this;
  }

 private:
  void rebind(const Sample& o) {
    right.alias_ = o.right.alias_ ? &left : nullptr;
    fileChannels = o.fileChannels;
  }
};

using SamplePtr = std::shared_ptr<const Sample>;

// Decodes a file by content (WAV, FLAC, Ogg Vorbis also inside WAV, WavPack), else by
// extension (.mp3). nullptr on failure.
SamplePtr loadSample(const std::string& path, std::string* err = nullptr);
// K-480 Q6: how a file is read. foldSurround: a 6- or 8-channel file (5.1 / 7.1, engine/Spatial.h order) is folded to
// stereo (ITU-R BS.775, spatial::foldDown) instead of keeping its front left and right. Only on an explicit user choice,
// never on load by default (user decision 12-18). Other channel counts read the same either way.
struct SampleLoadOptions {
  bool foldSurround = false;
};
SamplePtr loadSample(const std::string& path, const SampleLoadOptions& how, std::string* err = nullptr);
bool isAudioFile(const std::string& path);
// K-161: the audio file name extensions Gridline opens (file dialogs, drops), lower case with the dot.
const std::vector<std::string>& audioFileExtensions();

// J-51: while a scope is alive, loading on its thread gives up as soon as
// *flag is true (loadSample returns nullptr, err "cancelled"): the file is read
// and decoded in blocks, the flag checked between them. The browser indexer
// stops within a block of a long file instead of after it. Scopes nest.
class DecodeCancelScope {
 public:
  explicit DecodeCancelScope(const std::atomic<bool>* flag);
  ~DecodeCancelScope();
  DecodeCancelScope(const DecodeCancelScope&) = delete;
  DecodeCancelScope& operator=(const DecodeCancelScope&) = delete;

 private:
  const std::atomic<bool>* prev_;
};
// True when the calling thread's scope flag is set (decoders check it).
bool decodeCancelled();

// Thread-safe path → sample cache.
//
// get() decodes on the calling thread (or waits for a background decode of the
// same file already running). J-30: request() never blocks — it returns the
// sample once it is decoded and otherwise queues it for the background
// decoders; generation() changes whenever one finishes, so the app can rebuild
// its program (sounds that are not ready yet play silence) and show a loading
// state while pending() > 0. Offline renders use get() and so wait.
class SampleCache {
 public:
  ~SampleCache();
  SamplePtr get(const std::string& path);
  SamplePtr request(const std::string& path);
  // Decodes the files not cached yet on up to `threads` worker threads and
  // waits for them (J-25: projects reference hundreds of samples; decoding
  // them one by one dominated project load and the first render).
  void prefetch(const std::vector<std::string>& paths, int threads = 0);
  void clear();
  // Drops the samples nothing else holds any more (e.g. after a program swap
  // or a project change); returns how many were released.
  size_t trim();
  // What the decoded samples in the cache hold, in bytes, and how many (mono files count once).
  size_t bytes(size_t* count = nullptr) const;
  // Background decodes queued or running.
  int pending() const;
  bool isPending(const std::string& path) const;
  // Changes every time a background decode finishes.
  uint64_t generation() const { return gen_.load(std::memory_order_acquire); }
  // Blocks until no background decode is queued or running.
  void waitIdle();
  // Holds queued decodes back (tests: a deterministic "not decoded yet" state).
  void pauseBackground(bool paused);
  // Takes these out of the background queue (a cancelled load: files not read yet stay unread).
  void dropQueued(const std::vector<std::string>& paths);
  // J-103 app quit: drops queued decodes and joins the background decoders (a running
  // decode finishes), before main() returns: none runs into static destruction. get()
  // still decodes on the calling thread; request() queues nothing any more. Idempotent.
  // FRZ-1118 (0.7.8): waitMs >= 0 waits at most that long for a running decode (one stuck on a drive that
  // stopped answering never ends); false: some were left running (abandoned()), so the caller
  // must leave without static destruction.
  bool shutdown(int waitMs = -1);
  bool abandoned() const { return abandoned_; }
  // FRZ-1118: something a background reader made is ready: generation() changes (a rebuild).
  void bumpGeneration() { gen_.fetch_add(1, std::memory_order_acq_rel); }
  // J-111: a file that failed to load (not there yet) has arrived: the next
  // get() / request() tries again, and generation() changes so the app rebuilds.
  void forget(const std::string& path);
  // K-480 Q6: the files the open project plays folded to stereo (its SurroundSettings::foldFiles; the app sets it
  // before each build of its program). It is what a thread outside a FoldScope reads (the editors, the preview).
  // Returns true when the choice changed: the readings nothing plays any more then leave with trim().
  bool setFolded(const std::vector<std::string>& paths);
  bool folded(const std::string& path) const;  // (as this thread reads it)
  // For caches of what was made from files: a file's name in them (its path, with a mark when this thread reads it
  // folded), and what stands for the whole list in the key of a state that may name several files ("" without one).
  std::string readingKey(const std::string& path) const;
  std::string foldKey() const;
  // While an instance lives on a thread, that thread reads files as the given list says: a song built or rendered
  // reads its own choice, whichever project is open and whatever is switched there meanwhile. Both readings of a
  // file may be cached at once. Nests (the innermost wins); the list is copied.
  class FoldScope {
   public:
    explicit FoldScope(const std::vector<std::string>& foldFiles);
    ~FoldScope();
    FoldScope(const FoldScope&) = delete;
    FoldScope& operator=(const FoldScope&) = delete;

   private:
    std::set<std::string> files_;
    const std::set<std::string>* prev_;
  };
  // A file that failed to load is not given up for good: every local file in the failed list whose
  // existence, size or modification time changed since it failed is forgotten (the next get() or
  // request() reads it, and generation() changes, so programs build again and editors redraw). The
  // app calls it each frame; it looks at the files at most once every `minInterval` seconds. Files
  // on a web or network drive are not looked at (a mount that stops answering holds the caller).
  // Interface or loader thread only, never the audio thread: it reads file status. Returns how many.
  int recheckFailed(double minInterval = 0.5);

  // K-321h: while an instance lives on a thread, get() and request() on that thread return the
  // given samples for their paths instead of the cache's (a render's own view of some files: the
  // Track Receipt's Heard pass plays silent twins). Other threads never see them; the cache is not
  // touched. Nests (the innermost wins); the map must outlive the instance.
  class Override {
   public:
    explicit Override(const std::map<std::string, SamplePtr>* samples);
    ~Override();
    Override(const Override&) = delete;
    Override& operator=(const Override&) = delete;

   private:
    const std::map<std::string, SamplePtr>* prev_;
  };

  // While an instance lives on a thread, get() on that thread behaves like
  // request() (program builds in the app: nothing waits for the disk).
  class NonBlocking {
   public:
    NonBlocking();
    ~NonBlocking();
    NonBlocking(const NonBlocking&) = delete;
    NonBlocking& operator=(const NonBlocking&) = delete;

    // J-190: true on a thread inside a NonBlocking scope (app program builds:
    // background work is used once it is ready, never waited for).
    static bool active();

   private:
    bool prev_;
  };

 private:
  // The cache, the queue and the failed list hold one entry per reading of a file: its path, or the path with a mark
  // when it is read folded (keyLocked: as this thread reads it).
  std::string keyLocked(const std::string& path) const;
  SamplePtr decodeLocked(std::unique_lock<std::mutex>& lk, const std::string& key);
  void enqueueLocked(const std::string& key);
  void worker();
  mutable std::mutex mu_;
  std::condition_variable done_;  // a decode finished
  std::condition_variable work_;  // the queue has work
  std::map<std::string, SamplePtr> cache_;
  // What a failed file looked like when it failed (recheckFailed): known false for files not looked at.
  struct FailStamp {
    bool known = false, exists = false;
    long long mtime = 0;
    unsigned long long size = 0;
    bool operator==(const FailStamp& o) const { return known == o.known && exists == o.exists && mtime == o.mtime && size == o.size; }
  };
  static FailStamp stampOf(const std::string& path);
  std::map<std::string, FailStamp> failed_;
  long long recheckedAtMs_ = -1;  // (steady clock, mu_)
  std::set<std::string> inflight_;  // being decoded right now
  std::set<std::string> folded_;    // K-480 Q6: the open project's choice (setFolded)
  std::deque<std::string> queue_;   // waiting for a background decoder
  std::vector<std::thread> workers_;
  bool stop_ = false, paused_ = false;
  int running_ = 0;         // decoder threads alive (mu_)
  bool abandoned_ = false;  // shutdown left a stuck decoder behind
  std::atomic<uint64_t> gen_{0};
};

SampleCache& sampleCache();

// FRZ-1118: the calling thread must not read `path` now: it is the interface thread, or a program
// build on it (SampleCache::NonBlocking), and the file is on a web or network drive (RemoteFs.h),
// where a mount that stops answering holds the reader in the kernel for as long as it likes (the
// interface froze that way, a project on an SMB share). Such code asks for the file instead:
// loadSample() then is sampleCache().request(), and other readers use readInBackground. Cheap: no
// file system call (the mount table is cached).
bool mustNotReadNow(const std::string& path);
// The first half of that: this thread asks for files rather than reading them when they are remote
// (the interface thread, a program build on it). Something built here without a file it asked
// for is incomplete: not to be kept as if it were whole.
bool readsDeferredHere();
// Runs `job` on a background thread, one at a time per `key` (a second call while one runs does
// nothing); when it ends, sampleCache().generation() changes, so the app builds its program again
// and picks up what the job made. For readers of files mustNotReadNow keeps off the interface.
void readInBackground(const std::string& key, std::function<void()> job);
// How many readInBackground jobs are running (tests).
int backgroundReadsRunning();

}  // namespace gl
