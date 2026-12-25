// Gridline — MIDI synchronisation (J-17): MIDI clock / song position / MTC
// generation at sample-accurate positions (audio thread, allocation-free),
// and following an external MIDI clock (tempo + start/stop/continue/SPP).
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace gl {

struct Song;

// A timestamped outgoing MIDI message (up to a 10-byte MTC full-frame sysex).
struct MidiOutEvent {
  int64_t sample = 0;  // absolute engine sample (AudioEngine sample counter)
  uint8_t size = 0;
  uint8_t data[10] = {};
};

// K-142 (0.7.8): a wakeup one thread waits on and another gives without ever blocking (a counting
// semaphore: on macOS a kqueue's user event, with a critical timer for waitFor that the system
// never coalesces; POSIX semaphore on Linux and the BSDs; a Windows semaphore, there with a
// high-resolution waitable timer for waitFor). post() is safe on the audio thread; one thread waits.
class WakeSignal {
 public:
  WakeSignal();
  ~WakeSignal();
  WakeSignal(const WakeSignal&) = delete;
  WakeSignal& operator=(const WakeSignal&) = delete;
  void post() noexcept;
  void wait();                  // until posted
  bool waitFor(double seconds);  // until posted (true) or `seconds` passed (false)

 private:
  void* h_ = nullptr;
#if defined(_WIN32)
  void* timer_ = nullptr;  // (the precise timer of waitFor, made on its first use)
#endif
};

// Single-producer / single-consumer ring of MidiOutEvents (audio → MIDI thread).
// K-142: the consumer can sleep until something is pushed (sleepUntilPushed): a push then
// wakes it, and nothing else does, so an idle ring costs no wakeups.
class MidiEventRing {
 public:
  static constexpr size_t kSize = 2048;
  bool push(const MidiOutEvent& e) {
    size_t h = head_.load(std::memory_order_relaxed);
    if (h - tail_.load(std::memory_order_acquire) >= kSize) return false;
    buf_[h % kSize] = e;
    head_.store(h + 1, std::memory_order_release);
    // (the consumer's flag is read after the event is published: see sleepUntilPushed)
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (sleeping_.load(std::memory_order_relaxed) && sleeping_.exchange(false))
      if (WakeSignal* w = waker_.load(std::memory_order_acquire)) w->post();
    return true;
  }
  // Consumer: waits on `w` until the next push (returns at once when the ring is not empty).
  // `w` may also be posted by others (to stop the consumer); then it returns too.
  void sleepUntilPushed(WakeSignal& w) {
    waker_.store(&w, std::memory_order_release);
    sleeping_.store(true, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    if (tail_.load(std::memory_order_relaxed) != head_.load(std::memory_order_acquire)) {
      sleeping_.store(false, std::memory_order_relaxed);
      return;
    }
    w.wait();
    sleeping_.store(false, std::memory_order_relaxed);
  }
  bool empty() const { return tail_.load(std::memory_order_relaxed) == head_.load(std::memory_order_acquire); }
  bool pop(MidiOutEvent& e) {
    size_t t = tail_.load(std::memory_order_relaxed);
    if (t == head_.load(std::memory_order_acquire)) return false;
    e = buf_[t % kSize];
    tail_.store(t + 1, std::memory_order_release);
    return true;
  }
  bool peek(MidiOutEvent& e) const {
    size_t t = tail_.load(std::memory_order_relaxed);
    if (t == head_.load(std::memory_order_acquire)) return false;
    e = buf_[t % kSize];
    return true;
  }

 private:
  MidiOutEvent buf_[kSize];
  std::atomic<size_t> head_{0}, tail_{0};
  std::atomic<bool> sleeping_{false};
  std::atomic<WakeSignal*> waker_{nullptr};
};

// K-142: the MIDI sync sender (the "gl-midi-send" thread of the app's MidiManager): sends each
// event of `ring` when `due(event)` (seconds on `now()`'s clock) comes, sleeping in between, and
// until something is pushed when the ring is empty. An event due more than a second from now (a
// clock that jumped) goes at once. Returns when `quit` is set and `wake` posted.
// `wakeups` (optional) counts the times it woke.
struct SyncSenderHooks {
  std::function<double(const MidiOutEvent&)> due;
  std::function<double()> now;
  std::function<void(const MidiOutEvent&)> send;
  std::function<void()> woke;
  // The system stretches timed waits (FreeBSD: by up to 5 % of the wait; Linux: a busy machine;
  // not macOS, where WakeSignal's timer is never coalesced): wait in shorter steps as the message
  // nears, so it is never late by more than a fraction of a millisecond. Waits that keep ending far later than that (four in
  // a row over twice their length and a millisecond) switch it to the tick timers' way below.
  bool coarseTimers = false;
  // The system ends timed waits only on its clock ticks (OpenBSD and NetBSD: 10 ms): sleeping
  // until a message is due wakes up to a tick or two late, so while one waits it looks every
  // half millisecond as the polling sender did (the wait rounds up to the next tick), and is
  // never later than that sender was. With nothing to send it still sleeps until a push.
  bool tickTimers = false;
};
// Sets the hooks' timer handling for this system; call it on the sender thread (on macOS it asks
// for the real-time policy, see makeSyncSenderRealtime).
void prepareSyncSender(SyncSenderHooks& h);
// macOS: gives the calling thread a real-time policy (other threads never hold it off when a
// message is due). False when refused, elsewhere, or with GRIDLINE_NO_REALTIME=1.
bool makeSyncSenderRealtime();
void runSyncSender(MidiEventRing& ring, WakeSignal& wake, const std::atomic<bool>& quit, const SyncSenderHooks& h);
// How early an event may go (seconds): one due within this of now is sent rather than waited for.
inline constexpr double kSyncSendEarly = 0.0002;

enum class SyncOut : uint8_t { Off = 0, Clock, Mtc24, Mtc25, Mtc2997Drop, Mtc30, Count };
const char* syncOutName(SyncOut s);

// SMPTE time for MTC (hours, minutes, seconds, frames) from a frame count.
struct Timecode {
  int h = 0, m = 0, s = 0, f = 0;
};
// Frames per second of an MTC mode (29.97 for drop-frame), and its nominal label rate.
double mtcFrameRate(SyncOut s);
int mtcNominalFps(SyncOut s);
int mtcRateCode(SyncOut s);  // 0 = 24, 1 = 25, 2 = 29.97 drop, 3 = 30
// Timecode of frame number `frame` (drop-frame labelling for 29.97 drop).
Timecode mtcTimecode(SyncOut s, int64_t frame);

// K-94 V6: a song with its own timecode (Song::timecode) in MIDI timecode: the kind its frame rate is sent as (48, 50, 60 ...
// at a half, a third or a quarter of it), at the rate's own speed (23.976: kind 24, 0.1 % slower), from its start timecode.
// Off: none, the times count from 00:00:00:00 in the kind the person chose.
struct MtcSong {
  SyncOut kind = SyncOut::Off;
  double fps = 0;            // frames a second really sent
  int64_t startQuarter = 0;  // the timecode at song time 0, in quarter frames of `kind`
  double zeroSec = 0;        // where song time 0 is (a clip grid before the song), in seconds
  bool on() const { return kind != SyncOut::Off; }
  bool operator==(const MtcSong& o) const { return kind == o.kind && fps == o.fps && startQuarter == o.startQuarter && zeroSec == o.zeroSec; }
  bool operator!=(const MtcSong& o) const { return !(*this == o); }
};
MtcSong mtcSong(const Song& s);
// Where a master stands in the song (seconds, negative: before the song's start) when a receiver that hears `rate` reads
// `seconds`: the master's 01:00:00:00 is the song's start when that is the song's start timecode.
double mtcSongSeconds(const MtcSong& song, SyncOut rate, double seconds);

// Generates sync messages for transport segments. Positions are ticks at
// `ppq`; clocks are sent 24 per quarter note. Call from the audio thread.
class MidiClockOut {
 public:
  void setMode(SyncOut m) { mode_ = m; }
  // The song's own timecode; taken up by the MTC modes only. Set both before start().
  void setSong(const MtcSong& s) { song_ = s; }
  const MtcSong& song() const { return song_; }
  SyncOut mode() const { return mode_; }
  void setPpq(int ppq) { ppq_ = ppq > 0 ? ppq : 96; }
  void setSampleRate(double sr) { sr_ = sr > 0 ? sr : 44100.0; }

  // The transport started at `tick` (`seconds` = its time), at sample `at`.
  void start(double tick, double seconds, int64_t at);
  // The transport stopped / paused at sample `at`.
  void stop(int64_t at);
  bool running() const { return running_; }

  // A contiguous stretch of playback: ticks [t0, t1), seconds [sec0, sec1),
  // `len` samples starting at absolute sample `at`. `sampleOf(tick)` returns
  // the sample offset of a tick from the segment start (fractional). A jump
  // from where the previous segment ended (loop wrap, locate) re-sends the
  // position first.
  template <class SampleOf>
  void segment(double t0, double t1, double sec0, double sec1, int64_t at, int len, SampleOf sampleOf) {
    if (mode_ == SyncOut::Off || len <= 0) return;
    if (!running_) return;
    if (pendingStart_) {
      pendingStart_ = false;
      announce(t0, sec0, at, true);
    } else if (std::fabs(t0 - nextTick_) > 1e-6) {
      announce(t0, sec0, at, false);
    }
    nextTick_ = t1;
    if (mode_ == SyncOut::Clock) {
      const double q = ppq_ / 24.0;
      for (int64_t k = static_cast<int64_t>(std::ceil(t0 / q - 1e-9)); static_cast<double>(k) * q < t1 - 1e-9; ++k) {
        int64_t off = static_cast<int64_t>(std::ceil(sampleOf(static_cast<double>(k) * q) - 1e-9));
        if (off < 0 || off >= len) continue;
        emit(at + off, 0xF8);
      }
    } else {
      const bool own = song_.on();
      const double r = (own ? song_.fps : mtcFrameRate(mode_)) * 4.0;  // quarter frames per second
      if (own) sec0 -= song_.zeroSec, sec1 -= song_.zeroSec;
      if (sec1 <= sec0) return;
      for (int64_t j = static_cast<int64_t>(std::ceil(sec0 * r - 1e-9)); static_cast<double>(j) / r < sec1 - 1e-12; ++j) {
        double off = (static_cast<double>(j) / r - sec0) / (sec1 - sec0) * len;
        int64_t o = static_cast<int64_t>(std::ceil(off - (own ? 1e-6 : 1e-9)));  // (hours in, a double is off by more than 1e-9 of a sample)
        if (o < 0 || o >= len) continue;
        if (j + song_.startQuarter >= 0) quarterFrame(at + o, j + song_.startQuarter);
      }
    }
  }

  // Events produced so far (consumed by the caller).
  MidiEventRing* out = nullptr;
  int dropped() const { return dropped_; }

 private:
  void emit(int64_t at, uint8_t a, int size = 1, uint8_t b = 0, uint8_t c = 0);
  void announce(double tick, double sec, int64_t at, bool fresh);
  void quarterFrame(int64_t at, int64_t index);
  void fullFrame(double sec, int64_t at);
  SyncOut kind() const { return song_.on() ? song_.kind : mode_; }  // the MTC kind sent
  SyncOut mode_ = SyncOut::Off;
  MtcSong song_;
  int ppq_ = 96;
  double sr_ = 44100.0;
  bool running_ = false, pendingStart_ = false;
  double startTick_ = 0, startSec_ = 0, nextTick_ = 0;
  int dropped_ = 0;
};

// Follows an incoming MIDI clock: tempo from the clock interval, transport
// commands from start / continue / stop / song position pointer.
class MidiClockFollower {
 public:
  struct Cmd {
    enum Kind { Start, Continue, Stop, Locate } kind = Start;
    double sixteenths = 0;  // Locate: song position in 16th notes
  };
  // A system real-time / common message received at `timeSec` (seconds, any epoch).
  void message(uint8_t status, uint8_t d1, uint8_t d2, double timeSec);
  bool hasTempo() const { return count_ >= 7; }
  double bpm() const { return bpm_; }
  bool running() const { return running_; }
  // Clocks counted since start / continue (24 per quarter note).
  int64_t clocks() const { return clocks_; }
  std::vector<Cmd> takeCommands();
  void reset();

 private:
  static constexpr int kWindow = 24;
  double times_[kWindow + 1] = {};
  int count_ = 0, head_ = 0;
  double bpm_ = 0;
  bool running_ = false;
  int64_t clocks_ = 0;
  std::vector<Cmd> cmds_;
};

// ---------------------------------------------------------------- receiving (MI-02)

// Where the transport takes its time from.
enum class SyncSource : uint8_t { Internal = 0, Clock, Mtc, Count };
const char* syncSourceName(SyncSource s);
// MTC rate code (0 = 24, 1 = 25, 2 = 29.97 drop, 3 = 30 fps) → SyncOut rate.
SyncOut mtcRateFromCode(int code);
// Inverse of mtcTimecode: the frame number a timecode label stands for.
int64_t mtcFrameOf(SyncOut rate, const Timecode& t);

// Decodes incoming MIDI time code: quarter frames (F1 0nnndddd, eight per two
// frames) and full-frame messages (F0 7F <device> 01 01 hh mm ss ff F7).
// Times are seconds on any monotonic clock. Not thread-safe (feed and read
// under the caller's lock).
class MtcReceiver {
 public:
  void reset();
  // One complete MIDI message received at `t`. Returns true when it was MTC.
  bool message(const uint8_t* m, size_t n, double t);
  // Quarter frames arrive in order (at least one full timecode assembled) and
  // the latest is less than `timeout` seconds old.
  bool locked(double now, double timeout = 0.25) const;
  bool hasPosition() const { return hasPos_; }
  // Timecode position in seconds at `now`: extrapolated from the latest
  // quarter frame while locked (at most a few frames ahead), else the last
  // position received.
  double seconds(double now) const;
  SyncOut rate() const { return rate_; }
  Timecode timecode() const { return tc_; }  // last complete label (quarter frames or full frame)
  // A full-frame message located the position since the last call.
  bool takeLocate(double& seconds);
  int64_t quarterFrames() const { return qfCount_; }
  int dropouts() const { return dropouts_; }  // quarter frames out of sequence

 private:
  uint8_t nib_[8] = {};
  int expect_ = -1;     // next expected piece (-1 = waiting for piece 0)
  int seqRun_ = 0;      // quarter frames in sequence
  bool hasPos_ = false, assembled_ = false;
  double anchorSec_ = 0, anchorTime_ = -1e9;  // position at the latest quarter frame
  double lastQf_ = -1e9;
  SyncOut rate_ = SyncOut::Mtc30;
  Timecode tc_;
  bool locate_ = false;
  double locateSec_ = 0;
  int64_t qfCount_ = 0;
  int dropouts_ = 0;
};

// Chases an external master position with the local transport: starts and
// stops with the master, locates on full-frame / song-position jumps, and
// relocates when the local position drifts further than the tolerance from
// the master's (positions in any unit, e.g. seconds for MTC, ticks for clock).
class SyncChase {
 public:
  struct Action {
    enum Kind { None, Start, Stop, Locate } kind = None;
    double position = 0;  // Start / Locate: where the local transport goes
  };
  double offset = 0;        // local = master + offset
  double tolerance = 0.05;  // drift beyond this relocates
  int confirm = 3;          // updates in a row beyond the tolerance before a relocation
  double settle = 0.2;      // seconds after a start / relocation during which drift is ignored
  // One update (UI thread, every frame). `masterRunning`: the master's
  // transport rolls (MTC locked / clock running); `masterPos` its position.
  Action update(double now, bool masterRunning, double masterPos, bool localPlaying, double localPos);
  double drift() const { return drift_; }  // smoothed local − (master + offset)
  int relocations() const { return relocations_; }
  bool chasing() const { return chasing_; }  // following a running master
  void reset();

 private:
  bool chasing_ = false;
  double drift_ = 0, settleUntil_ = -1e9;
  int over_ = 0, relocations_ = 0;
};

}  // namespace gl
