// Gridline - K-472 V7: recording spill (RecordSpill.h).
#include "RecordSpill.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "Platform.h"
#include "Project.h"
#include "ClampSafe.h"
#if defined(_WIN32)
#include <io.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace gl::recspill {
namespace fs = std::filesystem;

namespace {

constexpr int64_t kGB = int64_t{1} << 30;
constexpr size_t kHeader = 44;

std::mutex gProbeMu;
std::function<Space(const std::string&)> gProbe;

// The bytes are on the disk (false: the system says they are not; a drive that cannot sync counts as written).
bool syncFile(std::FILE* f, int* errnum) {
  if (std::fflush(f) != 0) {
    if (errnum) *errnum = errno ? errno : EIO;
    return false;
  }
  errno = 0;
  if (platform::syncOpenFile(f)) return true;  // K-472 V9: one durable-file layer per system
  if (errnum) *errnum = errno ? errno : EIO;
  return false;
}

// K-779: fseek's position is a long, 32 bits on Windows: past 2 GB it was negative and the take's file stopped there.
bool seekTo(std::FILE* f, uint64_t pos) {
#if defined(_WIN32)
  return _fseeki64(f, static_cast<long long>(pos), SEEK_SET) == 0;
#else
  return fseeko(f, static_cast<off_t>(pos), SEEK_SET) == 0;
#endif
}

void syncFolder(const fs::path& dir) { platform::syncFolder(dir.empty() ? std::string(".") : dir.u8string()); }

void put16(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
}
uint32_t get32(const uint8_t* p) { return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24; }
uint16_t get16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

// The same rounding Stop's WAV writer uses (edison writeWavFile).
int32_t quantize(float x, int bits) {
  const double full = static_cast<double>(1 << (bits - 1));
  const double v = std::nearbyint(static_cast<double>(x) * full);
  return static_cast<int32_t>(gl::clampSafe(v, -full, full - 1));
}

void header(uint8_t* h, int channels, double sr, int bits, uint64_t dataBytes) {
  const uint32_t align = static_cast<uint32_t>(channels * bits / 8);
  const uint32_t rate = static_cast<uint32_t>(std::lround(sr));
  const uint32_t data = static_cast<uint32_t>(std::min<uint64_t>(dataBytes, 0xFFFFFFF0ull));
  std::memcpy(h, "RIFF", 4);
  put32(h + 4, static_cast<uint32_t>(std::min<uint64_t>(uint64_t{36} + data, 0xFFFFFFFFull)));  // (a full file: the most it holds)
  std::memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16);
  put16(h + 20, bits == 32 ? 3 : 1);
  put16(h + 22, static_cast<uint32_t>(channels));
  put32(h + 24, rate);
  put32(h + 28, rate * align);
  put16(h + 32, align);
  put16(h + 34, static_cast<uint32_t>(bits));
  std::memcpy(h + 36, "data", 4);
  put32(h + 40, data);
}

// (writeFileSynced takes its own turn of the fault switch.)
bool writeTextSynced(const std::string& path, const std::string& text, int* errnum, std::string* err) {
  errno = 0;
  std::string why;
  if (writeFileSynced(path, text, &why)) return true;
  if (errnum) *errnum = errno ? errno : EIO;
  if (err) *err = why;
  return false;
}

std::string fmtNum(double v) {
  char b[64];
  std::snprintf(b, sizeof b, "%.17g", v);
  return b;
}

}  // namespace

// ------------------------------------------------------------------ info

std::string infoText(const TakeInfo& t) {
  std::ostringstream o;
  o << "gridline-recording-take 1\n";
  o << "mixer=" << t.mixer << "\n";
  o << "start=" << fmtNum(t.startTick) << "\n";
  o << "pass=" << t.pass << "\n";
  o << "channels=" << t.channels << "\n";
  o << "rate=" << fmtNum(t.sampleRate) << "\n";
  o << "bits=" << t.bits << "\n";
  o << "punchIn=" << (t.punchIn ? 1 : 0) << "\n";
  o << "punchOut=" << (t.punchOut ? 1 : 0) << "\n";
  o << "punchInTick=" << fmtNum(t.punchInTick) << "\n";
  o << "punchOutTick=" << fmtNum(t.punchOutTick) << "\n";
  o << "padBefore=" << t.padBefore << "\n";
  o << "padAfter=" << t.padAfter << "\n";
  o << "done=" << (t.done ? 1 : 0) << "\n";
  o << "name=" << t.name << "\n";  // last: the rest of the line is the name
  return o.str();
}

bool parseInfo(const std::string& text, TakeInfo& out) {
  std::istringstream in(text);
  std::string line;
  if (!std::getline(in, line) || line.rfind("gridline-recording-take", 0) != 0) return false;
  TakeInfo t;
  bool haveMixer = false;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
    const char* c = v.c_str();
    if (k == "mixer") t.mixer = std::strtoull(c, nullptr, 10), haveMixer = true;
    else if (k == "start") t.startTick = std::strtod(c, nullptr);
    else if (k == "pass") t.pass = std::atoi(c);
    else if (k == "channels") t.channels = std::atoi(c);
    else if (k == "rate") t.sampleRate = std::strtod(c, nullptr);
    else if (k == "bits") t.bits = std::atoi(c);
    else if (k == "punchIn") t.punchIn = v == "1";
    else if (k == "punchOut") t.punchOut = v == "1";
    else if (k == "punchInTick") t.punchInTick = std::strtod(c, nullptr);
    else if (k == "punchOutTick") t.punchOutTick = std::strtod(c, nullptr);
    else if (k == "padBefore") t.padBefore = std::strtoll(c, nullptr, 10);
    else if (k == "padAfter") t.padAfter = std::strtoll(c, nullptr, 10);
    else if (k == "done") t.done = v == "1";
    else if (k == "name") t.name = v;
  }
  if (!haveMixer || (t.channels != 1 && t.channels != 2) || (t.bits != 16 && t.bits != 24 && t.bits != 32) || !(t.sampleRate > 0))
    return false;
  out = t;
  return true;
}

int64_t bytesPerSecond(int channels, double sampleRate, int bits) {
  return static_cast<int64_t>(std::ceil(sampleRate)) * channels * (bits / 8);
}

uint64_t hashFrames(const float* L, const float* R, int64_t frames, int channels, uint64_t h) {
  auto mix = [&h](float x) {
    uint32_t u;
    std::memcpy(&u, &x, 4);
    for (int i = 0; i < 4; ++i) {
      h ^= (u >> (8 * i)) & 0xFF;
      h *= 1099511628211ull;
    }
  };
  for (int64_t i = 0; i < frames; ++i) {
    mix(L[i]);
    if (channels == 2) mix(R ? R[i] : L[i]);
  }
  return h;
}

// ------------------------------------------------------------------ TakeFile

std::string infoPathOf(const std::string& wavPath) {
  fs::path p = fs::u8path(wavPath);
  p.replace_extension(".json");
  return p.u8string();
}

TakeFile::~TakeFile() { close(); }

void TakeFile::close() {
  if (f_) std::fclose(f_);
  f_ = nullptr;
}

bool TakeFile::create(const std::string& wavPath, const TakeInfo& info, int* errnum, std::string* err) {
  close();
  info_ = info;
  frames_ = 0;
  path_ = wavPath;
  if (!writeTextSynced(infoPathOf(wavPath), infoText(info), errnum, err)) return false;
  if (const int e = takeSyncedWriteFault()) {
    if (errnum) *errnum = e;
    if (err) *err = std::strerror(e);
    return false;
  }
  static std::atomic<int> serial{0};
  const std::string tmp = wavPath + ".tmp." + std::to_string(serial.fetch_add(1)) + "." +
                          std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
  std::FILE* f = platform::openFile(tmp, "wb");
  if (!f) {
    if (errnum) *errnum = errno;
    if (err) *err = std::strerror(errno);
    return false;
  }
  uint8_t h[kHeader];
  header(h, info.channels, info.sampleRate, info.bits, 0);
  int e = 0;
  const bool ok = std::fwrite(h, 1, kHeader, f) == kHeader && syncFile(f, &e);
  if (!ok) {
    e = e ? e : (errno ? errno : EIO);
    std::fclose(f);
    std::error_code ec;
    fs::remove(fs::u8path(tmp), ec);
    if (errnum) *errnum = e;
    if (err) *err = std::strerror(e);
    return false;
  }
  std::fclose(f);
  std::string why;
  if (!platform::replaceFile(tmp, wavPath, &why)) {  // (Windows: a write-through rename)
    const int re = errno ? errno : EIO;
    std::error_code ec;
    fs::remove(fs::u8path(tmp), ec);
    if (errnum) *errnum = re;
    if (err) *err = why;
    return false;
  }
  syncFolder(fs::u8path(wavPath).parent_path());
  f_ = platform::openFile(wavPath, "r+b");
  if (!f_) {
    if (errnum) *errnum = errno;
    if (err) *err = std::strerror(errno);
    return false;
  }
  return true;
}

bool TakeFile::rewriteInfo(const TakeInfo& info, int* errnum, std::string* err) {
  info_.done = info.done;
  info_.punchIn = info.punchIn, info_.punchOut = info.punchOut;
  info_.punchInTick = info.punchInTick, info_.punchOutTick = info.punchOutTick;
  info_.padBefore = info.padBefore, info_.padAfter = info.padAfter;
  return writeTextSynced(infoPathOf(path_), infoText(info_), errnum, err);
}

void TakeFile::add(const float* L, const float* R, int64_t frames) {
  if (frames <= 0) return;
  const int ch = info_.channels, bps = info_.bits / 8;
  const size_t at = pending_.size();
  pending_.resize(at + static_cast<size_t>(frames) * static_cast<size_t>(ch * bps));
  uint8_t* p = pending_.data() + at;
  for (int64_t i = 0; i < frames; ++i)
    for (int c = 0; c < ch; ++c) {
      const float x = c == 0 ? L[i] : (R ? R[i] : L[i]);
      if (bps == 4) {
        uint32_t u;
        std::memcpy(&u, &x, 4);
        put32(p, u);
        p += 4;
      } else {
        const int32_t q = quantize(x, info_.bits);
        *p++ = static_cast<uint8_t>(q);
        *p++ = static_cast<uint8_t>(q >> 8);
        if (bps == 3) *p++ = static_cast<uint8_t>(q >> 16);
      }
    }
  pendingFrames_ += frames;
}

bool TakeFile::flush(int* errnum, std::string* err) {
  if (!f_) {
    if (errnum) *errnum = EBADF;
    if (err) *err = "the take's file is not open";
    return false;
  }
  if (pendingFrames_ == 0) return true;
  const int ch = info_.channels, bps = info_.bits / 8;
  const uint64_t newData = static_cast<uint64_t>(frames_ + pendingFrames_) * static_cast<uint64_t>(ch * bps);
  if (newData > 0xFFFFFFF0ull) {
    if (errnum) *errnum = EFBIG;
    if (err) *err = "the take is too long for a WAV file";
    return false;
  }
  if (const int e = takeSyncedWriteFault()) {
    if (errnum) *errnum = e;
    if (err) *err = std::strerror(e);
    return false;
  }
  const uint64_t dataAt = kHeader + static_cast<uint64_t>(frames_) * static_cast<uint64_t>(ch * bps);
  int e = 0;
  bool ok = seekTo(f_, dataAt) && std::fwrite(pending_.data(), 1, pending_.size(), f_) == pending_.size() &&
            syncFile(f_, &e);
  if (ok) {  // the frames are on the disk: now the header counts them
    uint8_t h[kHeader];
    header(h, ch, info_.sampleRate, info_.bits, newData);
    ok = seekTo(f_, 0) && std::fwrite(h, 1, kHeader, f_) == kHeader && syncFile(f_, &e);
  }
  if (!ok) {
    e = e ? e : (errno ? errno : EIO);
    if (errnum) *errnum = e;
    if (err) *err = std::strerror(e);
    return false;
  }
  frames_ += pendingFrames_;
  pendingFrames_ = 0;
  pending_.clear();
  return true;
}

bool TakeFile::append(const float* L, const float* R, int64_t frames, int* errnum, std::string* err) {
  add(L, R, frames);
  return flush(errnum, err);
}

// ------------------------------------------------------------------ space

Space spaceOf(const std::string& dir) {
  {
    std::lock_guard<std::mutex> lk(gProbeMu);
    if (gProbe) return gProbe(dir);
  }
  std::error_code ec;
  fs::path p = fs::u8path(dir);
  while (!p.empty() && !fs::exists(p, ec)) {
    const fs::path up = p.parent_path();
    if (up == p) break;
    p = up;
  }
  const fs::space_info s = fs::space(p.empty() ? fs::path(".") : p, ec);
  if (ec) return {};
  return {static_cast<int64_t>(std::min<uintmax_t>(s.available, INT64_MAX)), static_cast<int64_t>(std::min<uintmax_t>(s.capacity, INT64_MAX))};
}

void setSpaceProbeForTests(std::function<Space(const std::string&)> probe) {
  std::lock_guard<std::mutex> lk(gProbeMu);
  gProbe = std::move(probe);
}

int64_t floorBytes(const Space& s) {
  const int64_t pct = s.capacity > 0 ? s.capacity / 20 : 0;
  return std::max<int64_t>(2 * kGB, pct);
}

bool roomFor(const Space& s, int64_t bytes) {
  if (s.available < 0) return true;
  return s.available - 2 * std::max<int64_t>(0, bytes) >= floorBytes(s);
}

bool committedOnDisk(const std::vector<std::string>& files, std::string* why) {
  for (const std::string& f : files) {
    errno = 0;
    if (platform::syncFile(f)) continue;
    const int e = errno;
    if (why)
      *why = fs::u8path(f).filename().u8string() + " is not on the disk" + (e ? std::string(" (") + std::strerror(e) + ")" : std::string());
    return false;
  }
  return true;
}

std::string noRoomWhy(const Space& s, int64_t bytes) {
  char b[128];
  std::snprintf(b, sizeof b, "free space below the floor: %.2f GB < %.2f GB", static_cast<double>(s.available) / static_cast<double>(kGB),
                static_cast<double>(floorBytes(s) + 2 * std::max<int64_t>(0, bytes)) / static_cast<double>(kGB));
  return b;
}

// ------------------------------------------------------------------ pointer

std::string pointerText(const Pointer& p) { return "gridline-recording 1\ndir=" + p.dir + "\nproject=" + p.project + "\n"; }

bool readPointer(const std::string& path, Pointer& out) {
  std::ifstream in(fs::u8path(path), std::ios::binary);
  if (!in) return false;
  std::string line;
  if (!std::getline(in, line) || line.rfind("gridline-recording ", 0) != 0) return false;
  Pointer p;
  while (std::getline(in, line)) {
    if (line.rfind("dir=", 0) == 0) p.dir = line.substr(4);
    else if (line.rfind("project=", 0) == 0) p.project = line.substr(8);
  }
  if (p.dir.empty()) return false;
  out = p;
  return true;
}

bool isSpillFolder(const std::string& dir, const std::string& sessionId) {
  if (dir.empty() || sessionId.empty()) return false;
  const fs::path p = fs::u8path(dir);
  return p.is_absolute() && p.filename().u8string() == sessionId && p.parent_path().filename().u8string() == "recording";
}

void removeSpill(const std::string& pointerPath, const std::string& sessionId) {
  Pointer p;
  std::error_code ec;
  if (readPointer(pointerPath, p) && isSpillFolder(p.dir, sessionId)) {
    const fs::path d = fs::u8path(p.dir);
    fs::remove_all(d, ec);
    if (fs::is_empty(d.parent_path(), ec) && !ec) fs::remove(d.parent_path(), ec);
    syncFolder(d.parent_path().parent_path());
  }
  fs::remove(fs::u8path(pointerPath), ec);
  syncFolder(fs::u8path(pointerPath).parent_path());
}

// ------------------------------------------------------------------ Spiller

Spiller::Spiller() { worker_ = std::thread([this] { run(); }); }

Spiller::~Spiller() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    quit_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
}

std::string Spiller::fileOf(const std::string& dir, int run, int take) {
  return (fs::u8path(dir) / fs::u8path(std::to_string(run) + "-" + std::to_string(take) + ".wav")).u8string();
}

bool Spiller::start(const std::string& dir, const std::string& pointer, const std::string& project, int run, int64_t expectedBytes,
                    std::string* why) {
  finish(false);
  {
    std::lock_guard<std::mutex> lk(mu_);
    reason_.clear();
  }
  stopped_ = false;
  stopErrno_ = 0;
  spills_ = 0;
  fed_.clear();
  if (const Space sp = spaceOf(dir); !roomFor(sp, expectedBytes)) {
    if (why) *why = noRoomWhy(sp, expectedBytes);
    stopped_ = true;
    stopErrno_ = ENOSPC;
    std::lock_guard<std::mutex> lk(mu_);
    reason_ = "the disk has too little free space (" + noRoomWhy(sp, expectedBytes) + ")";
    return false;
  }
  // The folder, each level made here synced into its parent.
  std::error_code ec;
  fs::path d = fs::u8path(dir);
  std::vector<fs::path> made;
  for (fs::path p = d; !p.empty() && !fs::exists(p, ec); p = p.parent_path()) {
    made.push_back(p);
    if (p.parent_path() == p) break;
  }
  fs::create_directories(d, ec);
  if (ec || !fs::is_directory(d, ec)) {
    if (why) *why = ec.message();
    stopWith(ec.value() ? ec.value() : EIO, ec.message());
    return false;
  }
  for (const fs::path& p : made) syncFolder(p.parent_path());
  int e = 0;
  std::string err;
  if (!pointer.empty() && !writeTextSynced(pointer, pointerText({d.u8string(), project}), &e, &err)) {
    if (why) *why = err;
    stopWith(e ? e : EIO, err);
    return false;
  }
  std::lock_guard<std::mutex> lk(mu_);
  dir_ = d.u8string();
  pointer_ = pointer;
  run_ = run;
  active_ = true;
  return true;
}

void Spiller::feed(int take, const TakeInfo& info, std::vector<float> L, std::vector<float> R) {
  if (!active_ || stopped_.load()) return;
  Fed& f = fed_[take];
  const int64_t n = static_cast<int64_t>(L.size());
  if (n == 0 && !(info.done && !f.infoDone)) return;
  if (hashing_) f.hash = hashFrames(L.data(), R.empty() ? nullptr : R.data(), n, info.channels, f.hash);
  f.frames += n;
  if (info.done) f.infoDone = true;
  Job j;
  j.take = take;
  j.info = info;
  j.L = std::move(L);
  j.R = std::move(R);
  {
    std::lock_guard<std::mutex> lk(mu_);
    q_.push_back(std::move(j));
  }
  cv_.notify_one();
}

void Spiller::endBatch() {
  if (!active_) return;
  Job j;
  j.batchEnd = true;
  {
    std::lock_guard<std::mutex> lk(mu_);
    q_.push_back(std::move(j));
  }
  cv_.notify_one();
}

int64_t Spiller::fedFrames(int take) const {
  const auto it = fed_.find(take);
  return it == fed_.end() ? 0 : it->second.frames;
}

uint64_t Spiller::fedHash(int take) const {
  const auto it = fed_.find(take);
  return it == fed_.end() ? kHashSeed : it->second.hash;
}

std::string Spiller::stopReason() const {
  std::lock_guard<std::mutex> lk(mu_);
  return reason_;
}

void Spiller::stopWith(int errnum, const std::string& why) {
  {
    std::lock_guard<std::mutex> lk(mu_);
    if (stopped_.load()) return;
    reason_ = why;
    q_.clear();
  }
  stopErrno_ = errnum;
  stopped_ = true;
}

void Spiller::run() {
  using clock = std::chrono::steady_clock;
  for (;;) {
    Job j;
    std::string dir;
    int runNo = 0;
    {
      std::unique_lock<std::mutex> lk(mu_);
      busy_ = false;
      idle_.notify_all();
      cv_.wait(lk, [&] { return quit_ || !q_.empty(); });
      if (q_.empty()) return;  // (quit_, nothing left)
      j = std::move(q_.front());
      q_.pop_front();
      busy_ = true;
      dir = dir_;
      runNo = run_;
    }
    if (stopped_.load()) continue;
    const auto t0 = clock::now();
    int e = 0;
    std::string err;
    if (!j.batchEnd) {  // frames: converted now, written at the batch's end
      std::unique_ptr<TakeFile>& tf = files_[j.take];
      if (!tf) {
        tf = std::make_unique<TakeFile>();
        if (!tf->create(fileOf(dir, runNo, j.take), j.info, &e, &err)) {
          stopWith(e, err);
          continue;
        }
      }
      tf->add(j.L.data(), j.R.empty() ? nullptr : j.R.data(), static_cast<int64_t>(j.L.size()));
      if (j.info.done) closedInfo_[j.take] = j.info;
      batchSeconds_ += std::chrono::duration<double>(clock::now() - t0).count();
      continue;
    }
    // One spill: every take's new frames to the disk (synced, then counted by its header).
    int64_t bytes = 4096;
    for (auto& [k, tf] : files_)
      if (tf) bytes += tf->pendingBytes();
    if (const Space sp = spaceOf(dir); !roomFor(sp, bytes)) {
      stopWith(ENOSPC, "the disk has too little free space (" + noRoomWhy(sp, bytes) + ")");
      continue;
    }
    bool ok = true;
    for (auto& [k, tf] : files_) {
      if (!tf || !tf->flush(&e, &err)) {
        ok = false;
        break;
      }
      if (auto c = closedInfo_.find(k); c != closedInfo_.end()) {
        if (!tf->rewriteInfo(c->second, &e, &err)) {
          ok = false;
          break;
        }
        closedInfo_.erase(c);
      }
    }
    if (!ok) {
      stopWith(e, err);
      continue;
    }
    batchSeconds_ += std::chrono::duration<double>(clock::now() - t0).count();
    if (batchSeconds_ > worstBatch_.load()) worstBatch_ = batchSeconds_;
    batchSeconds_ = 0;
    spills_.fetch_add(1);
  }
}

void Spiller::wait() {
  std::unique_lock<std::mutex> lk(mu_);
  idle_.wait(lk, [&] { return q_.empty() && !busy_; });
}

void Spiller::finish(bool remove) {
  if (!active_) return;
  if (remove) {
    std::lock_guard<std::mutex> lk(mu_);
    q_.clear();
  } else {
    endBatch();  // what was fed reaches the disk
  }
  wait();
  std::vector<std::string> paths;
  {
    std::lock_guard<std::mutex> lk(mu_);
    for (auto& [k, f] : files_) {
      if (f) {
        paths.push_back(f->path());
        f->close();
      }
    }
    files_.clear();
    closedInfo_.clear();
    active_ = false;
  }
  if (!remove) return;
  std::error_code ec;
  for (const std::string& p : paths) {
    fs::remove(fs::u8path(p), ec);
    fs::remove(fs::u8path(infoPathOf(p)), ec);
  }
  // Any file of this run the worker had started (an info written before a failed create).
  const std::string prefix = std::to_string(run_) + "-";
  for (fs::directory_iterator it(fs::u8path(dir_), ec), end; !ec && it != end; it.increment(ec))
    if (it->path().filename().u8string().rfind(prefix, 0) == 0) fs::remove(it->path(), ec);
  const fs::path d = fs::u8path(dir_);
  if (fs::is_empty(d, ec) && !ec) {
    fs::remove(d, ec);
    if (fs::is_empty(d.parent_path(), ec) && !ec) fs::remove(d.parent_path(), ec);
    if (!pointer_.empty()) fs::remove(fs::u8path(pointer_), ec);
  }
  syncFolder(d.parent_path());
}

// ------------------------------------------------------------------ reading

namespace {

struct Named {
  int run = 0, take = 0;
  fs::path wav;
};

std::vector<Named> wavsIn(const std::string& dir) {
  std::vector<Named> out;
  std::error_code ec;
  for (fs::directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec)) {
    const fs::path p = it->path();
    if (p.extension() != ".wav") continue;
    const std::string stem = p.stem().u8string();
    const size_t dash = stem.find('-');
    if (dash == std::string::npos) continue;
    Named n;
    n.run = std::atoi(stem.c_str());
    n.take = std::atoi(stem.c_str() + dash + 1);
    n.wav = p;
    out.push_back(n);
  }
  std::sort(out.begin(), out.end(), [](const Named& a, const Named& b) { return a.run != b.run ? a.run < b.run : a.take < b.take; });
  return out;
}

}  // namespace

int countTakes(const std::string& dir) {
  int n = 0;
  for (const Named& w : wavsIn(dir)) {
    std::error_code ec;
    if (fs::exists(fs::u8path(infoPathOf(w.wav.u8string())), ec) && fs::file_size(w.wav, ec) > kHeader) ++n;
  }
  return n;
}

std::vector<std::string> takeNames(const std::string& dir) {
  std::vector<std::string> out;
  for (const Named& w : wavsIn(dir)) {
    std::ifstream ii(fs::u8path(infoPathOf(w.wav.u8string())), std::ios::binary);
    std::stringstream ss;
    ss << ii.rdbuf();
    TakeInfo t;
    std::error_code ec;
    if (parseInfo(ss.str(), t) && fs::file_size(w.wav, ec) > kHeader) out.push_back(t.name);
  }
  return out;
}

std::vector<Take> readFolder(const std::string& dir, std::string* err) {
  std::vector<Take> out;
  for (const Named& w : wavsIn(dir)) {
    Take t;
    t.file = w.wav.u8string();
    std::ifstream ii(fs::u8path(infoPathOf(t.file)), std::ios::binary);
    std::stringstream ss;
    ss << ii.rdbuf();
    if (!parseInfo(ss.str(), t.info)) {
      if (err) *err = "unreadable take info: " + w.wav.filename().u8string();
      continue;
    }
    std::ifstream in(w.wav, std::ios::binary);
    uint8_t h[kHeader];
    if (!in.read(reinterpret_cast<char*>(h), kHeader) || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 36, "data", 4) != 0) continue;
    const int ch = get16(h + 22), bits = get16(h + 34), fmt = get16(h + 20);
    if (ch != t.info.channels || bits != t.info.bits || (bits == 32) != (fmt == 3)) continue;
    std::error_code ec;
    const uint64_t onDisk = fs::file_size(w.wav, ec) - kHeader;
    const uint64_t align = static_cast<uint64_t>(ch * bits / 8);
    const uint64_t data = std::min<uint64_t>(get32(h + 40), ec ? 0 : onDisk) / align * align;  // the header's count: the last spill
    const size_t frames = static_cast<size_t>(data / align);
    t.L.resize(frames);
    if (ch == 2) t.R.resize(frames);
    const int bps = bits / 8;
    // K-779: in pieces: one read of a take past 2 GB fails with some C++ libraries on Windows (and it needs half the memory).
    constexpr size_t kPiece = 1 << 18;
    std::vector<uint8_t> b(std::min(frames, kPiece) * static_cast<size_t>(align));
    bool whole = true;
    for (size_t from = 0; from < frames; from += kPiece) {
      const size_t to = std::min(frames, from + kPiece);
      whole = static_cast<bool>(in.read(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>((to - from) * static_cast<size_t>(align))));
      if (!whole) break;
      const uint8_t* p = b.data();
      for (size_t i = from; i < to; ++i)
        for (int c = 0; c < ch; ++c) {
          float x;
          if (bps == 4) {
            const uint32_t u = get32(p);
            std::memcpy(&x, &u, 4);
          } else {
            int32_t q = p[0] | p[1] << 8;
            if (bps == 3) q |= p[2] << 16;
            const int shift = 32 - bits;
            q = static_cast<int32_t>(static_cast<uint32_t>(q) << shift) >> shift;
            x = static_cast<float>(static_cast<double>(q) / static_cast<double>(1 << (bits - 1)));
          }
          (c == 0 ? t.L : t.R)[i] = x;
          p += bps;
        }
    }
    if (!whole) continue;
    out.push_back(std::move(t));
  }
  return out;
}

}  // namespace gl::recspill
