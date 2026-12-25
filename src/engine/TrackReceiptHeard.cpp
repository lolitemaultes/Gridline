// Gridline - K-321h: Heard, the renders (see TrackReceiptHeard.h).
#include "TrackReceiptHeard.h"
#include "core/ClampSafe.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include "../core/Automation.h"
#include "../core/Params.h"
#include "../core/PluginParams.h"
#include "../core/ReceiptHeard.h"
#include "../host/HostedPlugins.h"
#include "Render.h"
#include "Sample.h"
#include "TrackReceiptPass.h"

namespace gl::receipt {

namespace {

constexpr double kTailSeconds = 10;  // as measure(): reads up to 10 s after the song end count

RenderJob mixJob(int rate) {
  RenderJob j;
  j.sampleRate = rate;
  j.scope = RenderScope::Song;
  j.tail = TailMode::Fixed;  // (every render the same length: A, its null check and each B)
  j.fixedTailSeconds = kTailSeconds;
  j.threads = 1;
  return j;
}

// A file's silent twin: the same length, rate and channels, every sample 0.
SamplePtr silentTwin(const std::string& path) {
  SamplePtr src = sampleCache().get(path);
  if (!src) return nullptr;
  auto t = std::make_shared<Sample>();
  t->path = src->path;
  t->sampleRate = src->sampleRate;
  t->left.assign(src->frames(), 0.0f);
  if (src->mono()) t->setMono();
  else t->right.assign(src->frames(), 0.0f);
  return t;
}

size_t framesOf(const AudioBuffer& b) { return b.channels ? b.data.size() / b.channels : 0; }

// Jobs on up to `threads` threads (the calling one included).
void runJobs(const std::vector<std::function<void()>>& jobs, int threads) {
  std::atomic<size_t> next{0};
  auto worker = [&] {
    for (size_t k; (k = next++) < jobs.size();) jobs[k]();
  };
  // Installed plugins: their interface-thread calls reach it from every thread here, not only the calling one.
  const bool scoped = host::inUiThreadRenderScope();
  std::vector<std::thread> pool;
  for (int t = 1; t < std::min<int>(threads, static_cast<int>(jobs.size())); ++t)
    pool.emplace_back([&] {
      std::optional<host::UiThreadRenderScope> scope;
      if (scoped) scope.emplace();
      worker();
    });
  worker();
  for (std::thread& t : pool) t.join();
}

// How far a run is, in full renders (a song in windows counts what its windows cost): each render reports from inside
// itself, on its own thread, so the bar and the time left move evenly and the watch for hanging workers hears from it.
class Meter {
 public:
  explicit Meter(const std::function<void(double)>& out) : out_(out) {}
  // One render, or one song's windows. A copy goes to its thread; `to` takes 0..1 and never goes back.
  class Part {
   public:
    Part(Meter& m, double weight) : m_(&m), weight_(weight) { m.total_ += weight; }  // (before the threads start)
    void to(double f) {
      f = clampSafe(f, at_, 1.0);
      m_->add((f - at_) * weight_);
      at_ = f;
    }

   private:
    Meter* m_;
    double weight_, at_ = 0;
  };
  void finish() {
    if (out_) out_(1.0);
  }

 private:
  void add(double units) {
    if (!out_) return;
    const std::lock_guard<std::mutex> lock(lock_);
    done_ += units;
    shown_ = std::max(shown_, std::min(1.0, done_ / std::max(1e-9, total_)));  // (songs whose windows gave way add to the total)
    out_(shown_);
  }
  const std::function<void(double)>& out_;
  std::mutex lock_;
  double total_ = 0, done_ = 0, shown_ = 0;
};

// A render's own progress, passed on in steps of half a percent.
std::function<void(double)> inSteps(std::function<void(double)> to) {
  return [to = std::move(to), at = 0.0](double f) mutable {
    if (f - at < 0.005 && !(f >= 1.0 && at < 1.0)) return;
    at = f;
    to(f);
  };
}

// K-321o: windows. Song seconds from the render's start.
constexpr double kPreroll = 1.0;   // rendered before a window's first read (with and without its files): effects start warm
constexpr double kEndPad = 0.05;   // rendered after its last read (whole 10 ms windows)
constexpr double kAliveDb = 20.0;  // a tail within this of the floor still sounds
constexpr double kProbe = 4.0;     // the tail rendered after a window (when the next read is nearer than kHeardTailMax)
constexpr double kHold = 3.5;      // a tail that sounds in its last kHold seconds (longer than any delay's echo spacing,
                                   // 3 s) may still reach the next read: the windows join

struct Window {
  double a = 0, b = 0;  // first read .. last read
};

// The reads as windows: reads closer than two pre-rolls share one.
std::vector<Window> windowsOf(std::vector<Window> reads) {
  std::sort(reads.begin(), reads.end(), [](const Window& x, const Window& y) { return x.a < y.a; });
  std::vector<Window> out;
  for (const Window& r : reads) {
    if (!out.empty() && r.a - out.back().b <= 2 * kPreroll) out.back().b = std::max(out.back().b, r.b);
    else out.push_back(r);
  }
  return out;
}

// The tail rendered after window k to see whether the song still sounds when its next read starts:
// up to that read, at most kProbe (sounding at the probe's end, it is taken to reach the read). None
// after the last window, or when the next read is further than the stated maximum.
double tailAfter(const std::vector<Window>& w, size_t k) {
  if (k + 1 >= w.size()) return 0;
  const double gap = w[k + 1].a - w[k].b;
  return gap <= kHeardTailMax ? std::clamp(gap, 0.0, kProbe) : 0;
}

double windowSeconds(const std::vector<Window>& w, size_t k) { return std::min(kPreroll, w[k].a) + (w[k].b - w[k].a) + kEndPad + tailAfter(w, k); }
double windowCost(const std::vector<Window>& w) {  // song seconds rendered, three renders each (no joins)
  double s = 0;
  for (size_t k = 0; k < w.size(); ++k) s += windowSeconds(w, k);
  return 3 * s;
}

// K-321o: a tail that is quiet in the probe is over only when nothing on its way could have hidden it. The
// probe plays on with the transport stopped at the window's start, so a volume automation that is down
// there silences an echo that is still ringing, and a gate shut on it opens again with another sound.
// When something on the way of `owner`'s sound to the master could do that (tailMayReturn), its windows
// join over every gap up to kHeardTailMax, whatever the probe would hear.
//
// Effects whose output stays gone once it has faded, whatever the song position or the other sounds
// (their echoes are nearer than kHold). Every other effect, an installed plugin included, may bring
// it back.
bool steadyEffect(const PluginState& p) {
  static const std::set<std::string> steady = {
      "gl.delay", "gl.multidelay", "gl.banddelay", "gl.reverb", "gl.hall", "gl.convolver",
      "gl.eq", "gl.geq", "gl.drawneq", "gl.bankeq", "gl.freefilter", "gl.fastlp", "gl.bassboost", "gl.lowlift",
      "gl.comp", "gl.multiband", "gl.maximizer", "gl.clipper", "gl.master", "gl.emphasis", "gl.enhance", "gl.transient",
      "gl.dist", "gl.fastdist", "gl.overdrive", "gl.squeeze", "gl.waveshaper", "gl.bitcrush",
      "gl.chorus", "gl.ensemble", "gl.bbdchorus", "gl.flanger", "gl.phaser", "gl.vphaser", "gl.swirl",
      "gl.stereo", "gl.stereomatrix", "gl.spread", "gl.utility", "gl.mute",
      "gl.scope", "gl.spectro", "gl.meter", "gl.clock", "gl.notes", "gl.analyzer", "gl.tuner"};
  if (steady.count(p.type)) return true;
  if (p.type == "gl.limiter") return p.params.size() > pp::LimGateThresh && p.params[pp::LimGateThresh] <= -80.0f;  // (its noise gate off)
  return false;
}
// What the song moves while it plays: the owners of automated and modulated parameters (kSongId: the
// macros and the crossfader).
std::set<ObjectId> movedOwners(const Song& song) {
  std::set<ObjectId> out;
  const auto add = [&out](ObjectId o, uint32_t index) {
    if (o != kSongId || index >= static_cast<uint32_t>(SongParam::Count)) out.insert(o);  // (tempo, swing, pitch hide nothing)
  };
  for (const Clip& c : song.playlist)
    if (c.kind == ClipKind::Automation && !c.muted)
      if (const AutomationClip* a = song.automation(c.source)) add(a->owner, a->index);
  for (const Pattern& p : song.patterns)
    for (const PatternAutomation& a : p.automation) add(a.owner, a.index);
  for (const ModLink& l : song.modLinks)
    if (l.enabled) add(l.owner, l.index);
  return out;
}
bool tailMayReturn(const Song& song, ObjectId owner, const std::set<ObjectId>& moved) {
  const std::vector<const MixerTrack*> route = routeOf(song, owner);
  if (route.empty()) return true;
  bool rings = false, moves = moved.count(kSongId) > 0;
  for (const MixerTrack* t : route) {
    moves = moves || moved.count(t->id) > 0;
    for (const EffectSlot& sl : t->slots) {
      if (sl.plugin.type.empty()) continue;
      rings = true;  // (switched off too: automation may switch it on)
      if (sl.enabled && !t->disabled && !steadyEffect(sl.plugin)) return true;
    }
  }
  return rings && moves;
}

struct Clock {
  const Song* song = nullptr;
  RenderJob base;
  TempoMap tempo;
  Tick start = 0;
  double clock0 = 0;
  int rate = 44100;
  double floorDb = -60;
};

struct WindowOut {
  bool ok = false, same = true, alive = false;
  double nullDb = -200, seconds = 0;
  std::vector<std::pair<size_t, float>> db;  // (10 ms window of the full render, dB of A - B)
};

// One window rendered three times from the same start tick: A, its null check, and B (the song's
// files silent). The start is a whole output frame of the full render where the tempo allows, so
// the 10 ms windows are the full render's.
WindowOut renderWindow(const Clock& c, const Window& w, double tail, const std::map<std::string, SamplePtr>& twins, const std::atomic<bool>* cancel,
                       const std::function<void(double)>& progress) {  // 0..1 over its three renders
  WindowOut out;
  const Tick from = std::max<Tick>(c.start, static_cast<Tick>(std::floor(c.tempo.tickAtSeconds(c.clock0 + std::max(0.0, w.a - kPreroll)))));
  Tick best = from;
  double bestFrac = 1;
  for (Tick t = from; t >= std::max<Tick>(c.start, from - 256); --t) {
    const double f = c.tempo.samplesBetween(static_cast<double>(c.start), static_cast<double>(t), c.rate);
    const double frac = std::fabs(f - std::round(f));
    if (frac < bestFrac - 1e-12) {
      bestFrac = frac;
      best = t;
      if (frac < 1e-6) break;
    }
  }
  RenderJob j = c.base;
  j.scope = RenderScope::Range;
  j.start = best;
  j.end = std::max<Tick>(best + 1, static_cast<Tick>(std::ceil(c.tempo.tickAtSeconds(c.clock0 + w.b + kEndPad))));
  j.tail = TailMode::Fixed;
  j.fixedTailSeconds = tail;
  j.cancel = cancel;
  auto third = [&](int k) { j.progress = inSteps([&progress, k](double f) { progress((k + f) / 3.0); }); };
  third(0);
  const RenderResult a = renderAudio(*c.song, j);
  if (!a.error.empty() || a.cancelled) return out;
  third(1);
  const RenderResult a2 = renderAudio(*c.song, j);
  if (!a2.error.empty() || a2.cancelled) return out;
  RenderResult b;
  {
    const SampleCache::Override silence(&twins);  // (this thread's renders only)
    third(2);
    b = renderAudio(*c.song, j);
  }
  if (!b.error.empty() || b.cancelled) return out;
  const size_t ch = a.audio.channels, n = framesOf(a.audio);
  if (!ch || n == 0 || framesOf(b.audio) != n) return out;
  out.ok = true;
  out.seconds = static_cast<double>(n) / c.rate;
  out.nullDb = static_cast<double>(loudestDb(diffWindowsDb(a.audio.data, n, a2.audio.data, framesOf(a2.audio), ch, c.rate)));
  out.same = a.audio.data == b.audio.data;
  // A - B in the full render's windows lying wholly inside this render (as diffWindowsDb sums them).
  const int64_t off = std::llround(c.tempo.samplesBetween(static_cast<double>(c.start), static_cast<double>(best), c.rate));
  const size_t win = std::max<size_t>(1, static_cast<size_t>(std::llround(kHeardWindow * std::max(1, c.rate))));
  const size_t first = (static_cast<size_t>(off) + win - 1) / win, last = (static_cast<size_t>(off) + n) / win;
  for (size_t k = first; k < last; ++k) {
    double sum = 0;
    for (size_t ci = 0; ci < ch; ++ci)
      for (size_t g = k * win; g < (k + 1) * win; ++g) {
        const size_t i = g - static_cast<size_t>(off);
        const double x = static_cast<double>(a.audio.data[ci * n + i]), y = static_cast<double>(b.audio.data[ci * n + i]);
        sum += (x - y) * (x - y);
      }
    const double ms = sum / static_cast<double>(win * ch);
    out.db.emplace_back(k, ms > 0 ? static_cast<float>(std::max(-200.0, 10.0 * std::log10(ms))) : -200.0f);
  }
  // Does the song still sound after its last read, in the tail's last kHold seconds?
  if (tail > 0) {
    const double endSec = (static_cast<double>(off) + static_cast<double>(n)) / c.rate;
    const double from = std::max(w.b + kEndPad, endSec - kHold);
    for (const auto& [k, v] : out.db)
      if (static_cast<double>(k) * kHeardWindow >= from && static_cast<double>(v) >= c.floorDb - kAliveDb) out.alive = true;
  }
  return out;
}

}  // namespace

bool heardSilences(const Song& song, ObjectId owner) {
  if (const Clip* c = song.clip(owner)) return c->kind == ClipKind::Audio;
  if (const Channel* ch = song.channel(owner)) return ch->plugin.type == "gl.sampler";
  return false;
}

bool measureHeard(const Song& song, Measurement& m, const Report& r, const HeardOptions& o) {
  const SampleCache::FoldScope fold(song.surround.foldFiles);  // K-480 Q6: the files as this song plays them
  const Measurement::Heard before = std::exchange(m.heard, Measurement::Heard{});
  if (m.mode != "song" || m.cancelled) return false;
  auto cancelled = [&o] { return o.cancel && o.cancel->load(); };
  auto stopped = [&] {  // (cancelled: what an earlier run heard stays; the uses keep theirs, written only at the end)
    if (cancelled()) m.heard = before;
    return false;
  };
  // The songs and their files.
  struct One {
    std::string key;
    std::map<std::string, SamplePtr> twins;
    std::vector<size_t> uses;  // indexes into m.uses
    AudioBuffer b;
    bool ok = false;
    // K-321o: windows (when `windowed`): A - B per 10 ms window of the full render, and its null level.
    bool windowed = false, same = true;
    std::vector<Window> windows;
    std::vector<float> db;
    double nullDb = -200;
    bool returns = false;  // a tail the probe no longer hears may come back (tailMayReturn)
  };
  std::vector<One> songs;
  for (const SongRow& s : r.songs) {
    if (!o.songs.empty() && std::find(o.songs.begin(), o.songs.end(), s.key) == o.songs.end()) continue;
    One one;
    one.key = s.key;
    const std::set<std::string> files(s.files.begin(), s.files.end());
    for (size_t i = 0; i < m.uses.size(); ++i)
      if (files.count(m.uses[i].file) && m.uses[i].source == Use::Source::Measured && m.uses[i].measured && !m.uses[i].timed.empty())
        one.uses.push_back(i);
    if (one.uses.empty()) continue;
    for (const std::string& f : files)
      if (SamplePtr t = silentTwin(f)) one.twins[f] = t;
    songs.push_back(std::move(one));
  }
  if (songs.empty()) return false;
  // The output clock: measure()'s segments are song seconds from the arrangement's start.
  const RenderJob base = mixJob(o.sampleRate);
  Tick start = 0, end = 0;
  if (!renderScopeTicks(prepareRenderSong(song, base), base, start, end)) return false;
  Clock clock;
  clock.song = &song;
  clock.base = base;
  clock.tempo.build(song);
  clock.start = start;
  clock.clock0 = clock.tempo.secondsAt(static_cast<double>(start));
  clock.rate = o.sampleRate;
  clock.floorDb = o.floorDb;
  const double clock0 = clock.clock0;
  const double songSeconds = clock.tempo.secondsAt(static_cast<double>(end)) - clock0 + kTailSeconds;
  // K-321o: which songs render windows (never with a live area: its render is not the arrangement's).
  HeardStats stats;
  const std::set<ObjectId> moved = movedOwners(song);
  const bool canWindow = o.windows != HeardWindows::Full && song.live.areaEnd <= 0;
  for (One& one : songs) {
    std::vector<Window> reads;
    for (size_t i : one.uses)
      for (const Use::Timed& t : m.uses[i].timed) reads.push_back({std::min(t.a, t.b) - clock0, std::max(t.a, t.b) - clock0});
    one.windows = windowsOf(std::move(reads));
    for (size_t i : one.uses) {
      const Use& u = m.uses[i];
      one.returns = one.returns || tailMayReturn(song, u.owner, moved);
      for (const Clip& c : song.playlist)  // (one use may hold clips of several channels, each with its own route)
        if (!one.returns && c.kind == ClipKind::Audio)
          if (const Channel* ch = song.channel(c.source); ch && ch->plugin.data == u.file) one.returns = tailMayReturn(song, c.id, moved);
    }
    if (one.returns) {  // (joined before the probe: nothing it hears could keep them apart)
      std::vector<Window> joined;
      for (const Window& w : one.windows) {
        if (!joined.empty() && w.a - joined.back().b <= kHeardTailMax) joined.back().b = std::max(joined.back().b, w.b), ++stats.merges;
        else joined.push_back(w);
      }
      one.windows = std::move(joined);
    }
    one.windowed = canWindow && (o.windows == HeardWindows::Windows || windowCost(one.windows) < songSeconds);
  }
  std::mutex statsLock;
  Meter meter(o.progress);
  // Installed plugins outside a render scope (an assistant's request, on the interface thread): one after the other here,
  // another thread's calls would have nobody to take them.
  const bool alone = !host::inUiThreadRenderScope() && host::mayMakeHosted(song);
  const int threads = alone ? 1 : o.threads > 0 ? o.threads : static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u));
  // The renders: the full mix and its null check (when a song needs them), each full B, and each
  // song's windows, side by side.
  RenderJob ja = base;
  ja.cancel = o.cancel;
  RenderResult a, a2;
  bool haveA = false;
  auto fullB = [&](One& one) {
    return [&, part = Meter::Part(meter, 1)]() mutable {
      if (cancelled()) return;
      const SampleCache::Override silence(&one.twins);  // (this thread's renders only)
      RenderJob jb = base;
      jb.cancel = o.cancel;
      jb.progress = inSteps([&part](double f) { part.to(f); });
      RenderResult rb = renderAudio(song, jb);
      one.ok = rb.error.empty() && !rb.cancelled;
      one.b = std::move(rb.audio);
      part.to(1);
    };
  };
  auto windowJob = [&](One& one) {
    const double cost = std::max(1e-9, windowCost(one.windows));
    return [&, cost, part = Meter::Part(meter, cost / std::max(1e-9, songSeconds))]() mutable {
      std::vector<float> db;
      double rendered = 0;
      int nWin = 0, nMerge = 0;
      bool ok = true;
      for (size_t k = 0; k < one.windows.size() && ok;) {
        if (cancelled()) return;
        const double here = 3 * windowSeconds(one.windows, k);
        const WindowOut w = renderWindow(clock, one.windows[k], tailAfter(one.windows, k), one.twins, o.cancel,
                                         [&](double f) { part.to((3 * rendered + here * f) / cost); });
        ++nWin;
        rendered += w.seconds;
        if (!w.ok) ok = false;
        else if (w.alive && k + 1 < one.windows.size()) {  // the sound still reaches the next read: one window
          one.windows[k].b = one.windows[k + 1].b;
          one.windows.erase(one.windows.begin() + static_cast<std::ptrdiff_t>(k) + 1);
          ++nMerge;
        } else {
          for (const auto& [bin, v] : w.db) {
            if (db.size() <= bin) db.resize(bin + 1, -200.0f);
            db[bin] = std::max(db[bin], v);
          }
          one.nullDb = std::max(one.nullDb, w.nullDb);
          one.same = one.same && w.same;
          ++k;
        }
        // Auto: windows that grew past the full render's cost give way to it.
        if (o.windows == HeardWindows::Auto && 3 * rendered >= songSeconds) {
          one.windowed = false;
          break;
        }
      }
      {
        const std::lock_guard<std::mutex> lock(statsLock);
        stats.windows += nWin;
        stats.merges += nMerge;
        stats.windowSeconds += rendered;
      }
      if (one.windowed) {
        one.ok = ok;
        one.db = std::move(db);
      }
      part.to(1);
    };
  };
  std::vector<std::function<void()>> jobs;
  auto addFull = [&] {
    if (!haveA) {
      haveA = true;
      for (RenderResult* out : {&a, &a2})
        jobs.push_back([&, out, part = Meter::Part(meter, 1)]() mutable {
          RenderJob j = ja;
          j.progress = inSteps([&part](double f) { part.to(f); });
          *out = renderAudio(song, j);
          part.to(1);
        });
    }
  };
  for (One& one : songs)
    if (!one.windowed) addFull(), jobs.push_back(fullB(one));
    else jobs.push_back(windowJob(one));
  runJobs(jobs, threads);
  if (cancelled()) return stopped();
  jobs.clear();
  for (One& one : songs)  // (windows that gave way)
    if (!one.windowed && !one.ok) addFull(), jobs.push_back(fullB(one));
  runJobs(jobs, threads);
  if (cancelled()) return stopped();
  if (haveA && (!a.error.empty() || a.cancelled || a2.cancelled)) return stopped();
  meter.finish();
  // The null level: the full mix's, and every window's.
  const size_t ch = a.audio.channels;
  const size_t fa = framesOf(a.audio);
  m.heard.nullDb = haveA ? static_cast<double>(loudestDb(diffWindowsDb(a.audio.data, fa, a2.audio.data, framesOf(a2.audio), ch, a.sampleRate))) : -200.0;
  for (const One& one : songs)
    if (one.windowed && one.ok) m.heard.nullDb = std::max(m.heard.nullDb, one.nullDb);
  m.heard.floorDb = o.floorDb;
  if (m.heard.nullDb + kNullMarginDb > o.floorDb) {
    m.heard.floorDb = m.heard.nullDb + kNullMarginDb;
    m.heard.raised = true;
  }
  // The difference, mapped back onto what each use read.
  for (One& one : songs) {
    if (!one.ok) continue;
    (one.windowed ? stats.windowSongs : stats.fullSongs)++;
    m.heard.songs.push_back(one.key);
    if (one.windowed ? one.same : one.b.data == a.audio.data) {  // nothing changed although its files read: not silenced
      m.heard.unsilenced.push_back(one.key);
      continue;
    }
    std::vector<char> heard =
        one.windowed ? heardWindows(one.db, m.heard.floorDb) : heardWindows(diffWindowsDb(a.audio.data, fa, one.b.data, framesOf(one.b), ch, a.sampleRate), m.heard.floorDb);
    for (size_t i : one.uses) {
      Use& u = m.uses[i];
      if (!heardSilences(song, u.owner)) continue;  // (keeps what it reads)
      std::vector<Use::Timed> segs = u.timed;
      for (Use::Timed& t : segs) t.a -= clock0, t.b -= clock0;
      // Reads past the rendered end (a tail longer than the render) count as heard.
      double last = 0;
      for (const Use::Timed& t : segs) last = std::max(last, t.b);
      const size_t need = static_cast<size_t>(std::ceil(last / kHeardWindow)) + 1;
      if (heard.size() < need) heard.resize(need, 1);
      u.heard = heardSource(segs, heard);
      u.heardKnown = true;
    }
  }
  if (o.stats) *o.stats = stats;
  m.heard.ran = !m.heard.songs.empty();
  return m.heard.ran;
}

}  // namespace gl::receipt
