// Gridline - K-321 c: the trail of a rendered file (see ProvenanceRender.h).
#include "ProvenanceRender.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include "../core/PluginInfo.h"
#include "../core/ReceiptHashes.h"
#include "../core/SafeFs.h"
#include "../core/TrackReceipt.h"
#include "Sample.h"
#include "SampleTap.h"
#include "TrackReceiptPass.h"

namespace gl::prov {

namespace fs = std::filesystem;
using receipt::Seg;
using receipt::SourceMap;

namespace {

constexpr double kJoin = 0.001;  // seconds: runs this close continue each other

std::string nameOf(const std::string& path) { return fs::u8path(path).filename().u8string(); }

// The owners (channels, audio clips, mixer tracks) whose sound cannot reach the output: muted
// or at zero, or every route of theirs ends in a muted track (a mixer stem's song mutes all but
// its tracks). Their voices still read; what they read is not in the render. Anything that
// automation or a modulation link may bring back counts as heard (never less than it plays).
std::set<ObjectId> silentOwners(const Song& s) {
  std::set<ObjectId> automated;
  for (const AutomationClip& a : s.automations) automated.insert(a.owner);
  for (const Pattern& p : s.patterns)
    for (const PatternAutomation& a : p.automation) automated.insert(a.owner);
  for (const Channel& c : s.channels)
    if (!c.automationLanes.empty()) automated.insert(c.id);
  const bool linked = !s.modLinks.empty() || !s.links.empty();
  const auto may = [&](ObjectId id) { return linked || automated.count(id) > 0; };
  const ObjectId master = s.masterId();
  // A solo (the program's rule): the soloed tracks, what they send to and what feeds them stay.
  std::set<ObjectId> soloSet, soloKeep;
  for (const MixerTrack& t : s.mixer)
    if (t.solo) soloSet.insert(t.id);
  if (!soloSet.empty()) {
    soloKeep = soloSet;
    for (bool grew = true; grew;) {
      grew = false;
      for (const MixerTrack& t : s.mixer)
        for (const Send& sd : t.sends) {
          const bool from = soloKeep.count(t.id) > 0, to = soloKeep.count(sd.to) > 0;
          if (from && !to && soloSet.count(t.id)) grew |= soloKeep.insert(sd.to).second;
          const MixerTrack* dst = s.mixerTrack(sd.to);
          if (!from && to && soloSet.count(sd.to) && !(dst && dst->soloAlone)) grew |= soloKeep.insert(t.id).second;
        }
    }
    soloKeep.insert(master);
  }
  const auto off = [&](const MixerTrack& t) { return (t.muted && !may(t.id)) || (!soloSet.empty() && !soloKeep.count(t.id)); };
  std::map<ObjectId, bool> heard;  // mixer track -> reaches the output
  for (const MixerTrack& t : s.mixer) heard[t.id] = t.id == master ? !off(t) && (t.volume > 0 || may(t.id)) : false;
  for (bool grew = true; grew;) {
    grew = false;
    for (size_t i = 0; i < s.mixer.size(); ++i) {
      const MixerTrack& t = s.mixer[i];
      if (heard[t.id] || off(t)) continue;
      bool out = false;
      for (const Send& sd : t.sends) out = out || (!sd.sidechain && heard[sd.to] && (sd.preFader || t.volume > 0 || may(t.id)));
      for (const EffectSlot& sl : t.slots)  // send effects: parameter 0 is the destination track number
        if (sl.plugin.type == "gl.send" && !sl.plugin.params.empty()) {
          const long to = std::lround(sl.plugin.params[0]);
          out = out || (to >= 0 && static_cast<size_t>(to) < s.mixer.size() && heard[s.mixer[static_cast<size_t>(to)].id]);
        }
      if (out) heard[t.id] = grew = true;
    }
  }
  const auto trackHeard = [&](ObjectId id) {
    auto it = heard.find(id);
    return it == heard.end() ? heard[master] : it->second;  // no such track: the master
  };
  std::set<ObjectId> silent;
  for (const MixerTrack& t : s.mixer)
    if (!heard[t.id]) silent.insert(t.id);
  for (const Channel& c : s.channels) {
    bool out = trackHeard(c.mixerTrack);
    for (ObjectId a : c.auxOuts) out = out || (a != kNoId && trackHeard(a));
    if (((c.muted || c.gain <= 0) && !may(c.id)) || !out) silent.insert(c.id);
  }
  for (const Clip& k : s.playlist)
    if (k.kind == ClipKind::Audio && silent.count(k.source)) silent.insert(k.id);
  return silent;
}

size_t pow2AtLeast(size_t n) {
  size_t p = 1;
  while (p < n) p <<= 1;
  return p;
}

// Cuts a segment to output [lo, hi) (source mapped linearly); false when nothing is left.
bool cut(Seg& g, double lo, double hi) {
  const double a = std::max(g[0], lo), b = std::min(g[1], hi);
  if (!(b > a)) return false;
  const double k = (g[3] - g[2]) / (g[1] - g[0]);
  const Seg out{a, b, g[2] + (a - g[0]) * k, g[2] + (b - g[0]) * k};
  g = out;
  return true;
}

}  // namespace

struct Recorder::Data {
  Options o;
  std::vector<tap::WatchFile> watch;
  struct Hosted {
    std::string path;
    double seconds = 0;
  };
  std::vector<Hosted> hosted;  // used inside third-party plugins (or added whole): not watchable
  std::unique_ptr<tap::Pass> pass;
  size_t pairs = 0, segCap = 0;
  std::set<ObjectId> silent;  // owners whose reads are not in the render (silentOwners)
  // K-321: hashes the sources while the render runs (a file's first export reads it whole);
  // origin() waits for it.
  mutable std::thread warm;
  mutable std::mutex warmMutex;
  void startWarm() {
    if (!o.hashSources || !o.hashWhileRendering || (watch.empty() && hosted.empty())) return;
    std::vector<std::string> paths;
    for (const tap::WatchFile& w : watch) paths.push_back(w.path);
    for (const Hosted& h : hosted) paths.push_back(h.path);
    receipt::HashCache* hc = o.hashes ? o.hashes : &receipt::HashCache::shared();
    warm = std::thread([hc, paths = std::move(paths)] {
      for (const std::string& p : paths) hc->get(p);
    });
  }
  void joinWarm() const {
    std::lock_guard<std::mutex> lock(warmMutex);
    if (warm.joinable()) warm.join();
  }
  ~Data() { joinWarm(); }
};

Recorder::Recorder(const Song& song, const Options& o) : d_(std::make_unique<Data>()) {
  const SampleCache::FoldScope fold(song.surround.foldFiles);  // K-480 Q6: the files as this song plays them
  Data& d = *d_;
  d.o = o;
  const std::vector<receipt::FileRef> refs = receipt::fileRefs(song);
  d.silent = silentOwners(song);
  std::set<std::string> seen, seenHosted;
  std::map<ObjectId, size_t> refsOf;  // channel -> files it refers to (its audio clips are owners too)
  size_t pairs = 0;
  for (const receipt::FileRef& r : refs) {
    if (r.hosted) {
      if (d.silent.count(r.owner)) continue;
      if (!seenHosted.insert(r.path).second) continue;
      Data::Hosted h;
      h.path = r.path;
      if (safefs::toPath(r.path).is_absolute() && safefs::isFile(r.path))
        if (SamplePtr sp = sampleCache().get(r.path)) h.seconds = sp->seconds();
      d.hosted.push_back(h);
      continue;
    }
    ++pairs;
    if (r.channel) ++refsOf[r.owner];
    if (!seen.insert(r.path).second) continue;
    if (!(safefs::toPath(r.path).is_absolute() && safefs::isFile(r.path))) continue;
    tap::WatchFile w;
    w.path = r.path;
    if (SamplePtr sp = sampleCache().get(r.path)) w.seconds = sp->seconds();
    d.watch.push_back(w);
  }
  if (d.watch.empty()) return;
  for (const Clip& c : song.playlist)
    if (c.kind == ClipKind::Audio)
      if (auto it = refsOf.find(c.source); it != refsOf.end()) pairs += it->second;
  d.pairs = std::min<size_t>(tap::Pass::kMaxPairs, std::max<size_t>(64, pow2AtLeast(pairs * 2 + 8)));
  d.segCap = std::min(o.maxSegments, std::max<size_t>(1024, o.segmentsPerSource * d.watch.size()));
  tap::Pass::Options po;
  po.segments = true;
  po.segmentCapacity = d.segCap;
  po.maxPairs = static_cast<int>(d.pairs);
  d.pass = std::make_unique<tap::Pass>(d.watch, po);
  d.startWarm();
}

Recorder::Recorder(const std::vector<std::string>& files, const Options& o) : d_(std::make_unique<Data>()) {
  Data& d = *d_;
  d.o = o;
  std::set<std::string> seen;
  for (const std::string& f : files) {
    if (f.empty() || !seen.insert(f).second) continue;
    tap::WatchFile w;
    w.path = f;
    if (SamplePtr sp = sampleCache().get(f)) w.seconds = sp->seconds();
    d.watch.push_back(w);
  }
  if (d.watch.empty()) return;
  d.pairs = 64;
  d.segCap = std::min(o.maxSegments, std::max<size_t>(1024, o.segmentsPerSource * d.watch.size()));
  tap::Pass::Options po;
  po.segments = !o.rangesOnly;
  po.segmentCapacity = d.segCap;
  po.maxPairs = static_cast<int>(d.pairs);
  d.pass = std::make_unique<tap::Pass>(d.watch, po);
  d.startWarm();
}

Recorder::~Recorder() = default;

Options liveRecordingOptions() {
  Options o;
  o.hashWhileRendering = false;
  return o;
}

void Recorder::addWhole(const std::string& path, double seconds) {
  if (path.empty()) return;
  for (const Data::Hosted& h : d_->hosted)
    if (h.path == path) return;
  d_->hosted.push_back(Data::Hosted{path, seconds});
}

const tap::Pass* Recorder::pass() const { return d_->pass.get(); }
size_t Recorder::watched() const { return d_->watch.size(); }
size_t Recorder::pairs() const { return d_->pairs; }
size_t Recorder::segmentCapacity() const { return d_->segCap; }

std::vector<Seg> simplify(std::vector<Seg> segs) {
  segs.erase(std::remove_if(segs.begin(), segs.end(), [](const Seg& g) { return !(g[1] > g[0]); }), segs.end());
  std::stable_sort(segs.begin(), segs.end(), [](const Seg& a, const Seg& b) { return a[0] < b[0]; });
  std::vector<Seg> out;
  out.reserve(segs.size());
  for (const Seg& g : segs) {
    const double kg = (g[3] - g[2]) / (g[1] - g[0]);
    bool joined = false;
    // Voices of one source interleave: a run may continue any of the last few.
    for (size_t back = 0; back < 8 && back < out.size() && !joined; ++back) {
      Seg& p = out[out.size() - 1 - back];
      if (std::fabs(g[0] - p[1]) > kJoin || std::fabs(g[2] - p[3]) > kJoin) continue;
      const double kp = (p[3] - p[2]) / (p[1] - p[0]);
      if (std::fabs(kp - kg) > 1e-3 * std::max(1.0, std::fabs(kp))) continue;
      p[1] = g[1], p[3] = g[3];
      joined = true;
    }
    if (!joined) out.push_back(g);
  }
  std::stable_sort(out.begin(), out.end(), [](const Seg& a, const Seg& b) { return a[0] < b[0]; });
  return out;
}

receipt::OriginV2 Recorder::origin(double lengthSeconds, double wrapSeconds, const std::string& kind, double startSeconds) const {
  const Data& d = *d_;
  receipt::OriginV2 o;
  o.version = 2;
  o.v1.kind = kind;
  o.length = std::max(0.0, lengthSeconds);
  const double end = o.length > 0 ? o.length : 1e300;
  d.joinWarm();
  receipt::HashCache* hc = d.o.hashes ? d.o.hashes : &receipt::HashCache::shared();
  const auto fill = [&](SourceMap& m, const std::string& path, double seconds) {
    m.source = path;
    m.sourceName = nameOf(path);
    m.sourceLength = seconds;
    if (d.o.hashSources) m.sourceHash = hc->get(path);
  };
  if (d.pass) {
    const bool logFull = d.pass->segmentsFull();
    struct Per {
      std::vector<Seg> segs;
      receipt::Ranges ranges;
      bool untimed = false;  // a read without its output time
      bool pitched = false;
      double semis0 = 0, semis1 = 0;
      int64_t chops = 0;
    };
    std::map<int, Per> per;
    for (const tap::Use& u : d.pass->uses()) {
      if (u.file < 0 || static_cast<size_t>(u.file) >= d.watch.size() || u.ranges.empty() || d.silent.count(u.owner)) continue;
      Per& p = per[u.file];
      for (const tap::Range& r : u.ranges)
        if (!(r.cue && r.b - r.a < receipt::kMinHeard)) p.ranges.push_back(receipt::Range{r.a, r.b});
      p.chops += u.jumps;
      if (u.pitched > 0) {
        p.semis0 = p.pitched ? std::min(p.semis0, u.semisMin) : u.semisMin;
        p.semis1 = p.pitched ? std::max(p.semis1, u.semisMax) : u.semisMax;
        p.pitched = true;
      }
      if (u.segments.empty()) p.untimed = true;
      for (const tap::Segment& s : u.segments) {
        Seg g{s.outA, s.outB, s.srcA, s.srcB};
        if (!(g[1] > g[0])) continue;
        if (wrapSeconds > 0) {  // a Wrap tail: what plays past the body sounds at its start
          while (g[1] > wrapSeconds) {
            Seg head = g, tail = g;
            if (cut(head, g[0], wrapSeconds)) p.segs.push_back(head);
            if (!cut(tail, wrapSeconds, g[1])) break;
            tail[0] -= wrapSeconds, tail[1] -= wrapSeconds;
            g = tail;
          }
        }
        g[0] -= startSeconds, g[1] -= startSeconds;
        if (cut(g, 0.0, end)) p.segs.push_back(g);
      }
    }
    for (auto& [file, p] : per) {
      if (p.ranges.empty()) continue;
      SourceMap m;
      fill(m, d.watch[static_cast<size_t>(file)].path, d.watch[static_cast<size_t>(file)].seconds);
      std::vector<Seg> segs = simplify(std::move(p.segs));
      if (d.o.rangesOnly || logFull || p.untimed || segs.size() > d.o.segmentsPerSource) {
        m.ranges = receipt::unite(p.ranges);  // incomplete: somewhere in what was read
        o.complete = false;
      } else if (segs.empty()) {
        continue;  // read only outside the written file (a tail cut off, say)
      } else {
        double k0 = 1e300, k1 = 0;
        for (const Seg& g : segs) {
          const double k = std::fabs(g[3] - g[2]) / (g[1] - g[0]);
          k0 = std::min(k0, k), k1 = std::max(k1, k);
        }
        m.speed = {k0, k1};
        m.segs = std::move(segs);
        receipt::compactLoops(m);
      }
      if (p.pitched) m.pitch = {p.semis0, p.semis1};
      m.chops = static_cast<int>(std::min<int64_t>(p.chops, 1 << 30));
      o.maps.push_back(std::move(m));
    }
  }
  // Files played inside third-party plugins: somewhere in the whole file (as the receipt counts them).
  for (const Data::Hosted& h : d.hosted) {
    SourceMap m;
    fill(m, h.path, h.seconds);
    if (h.seconds <= 0) m.sourceHash.clear();
    const double len = h.seconds > 0 ? h.seconds : o.length;
    if (!(len > 0)) continue;
    m.ranges.push_back(receipt::Range{0, len});
    o.complete = false;
    o.maps.push_back(std::move(m));
  }
  o.v1 = receipt::v1View(o);
  return o;
}

receipt::OriginV2 originOf(const Recorder& rec, const RenderResult& r, const RenderJob& job, const std::string& kind) {
  const int rate = std::max(1, r.sampleRate);
  const double wrap = job.tail == TailMode::Wrap ? static_cast<double>(r.bodyFrames) / rate : 0.0;
  return rec.origin(static_cast<double>(r.audio.frames) / rate, wrap, kind);
}

receipt::OriginV2 linear(const std::string& source, double a, double b, double lengthSeconds, bool reverse, const std::string& kind,
                         receipt::HashCache* hashes, double sourceLength) {
  receipt::OriginV2 o;
  o.version = 2;
  o.v1.kind = kind;
  o.length = std::max(0.0, lengthSeconds);
  if (source.empty() || !(b > a) || !(o.length > 0)) {
    o.v1.source = source;
    o.v1.rangeKnown = false;
    return o;
  }
  SourceMap m;
  m.source = source;
  m.sourceName = nameOf(source);
  if (sourceLength >= 0) m.sourceLength = sourceLength;
  else if (SamplePtr sp = sampleCache().get(source)) m.sourceLength = sp->seconds();
  receipt::HashCache* hc = hashes ? hashes : &receipt::HashCache::shared();
  m.sourceHash = hc->get(source);
  m.segs.push_back(reverse ? Seg{0, o.length, b, a} : Seg{0, o.length, a, b});
  m.speed = {(b - a) / o.length, (b - a) / o.length};
  o.maps.push_back(std::move(m));
  o.v1 = receipt::v1View(o);
  return o;
}

bool write(const std::string& file, receipt::OriginV2 o, receipt::HashCache* hashes) {
  if (o.maps.empty()) {
    std::error_code ec;
    fs::remove(fs::u8path(receipt::originPath(file)), ec);  // an earlier file's trail would be wrong
    return false;
  }
  receipt::HashCache* hc = hashes ? hashes : &receipt::HashCache::shared();
  o.hash = hc->get(file);
  return receipt::writeOriginV2(file, o);
}

void remember(Song& song, const std::string& file, const receipt::OriginV2& o0, receipt::HashCache* hashes) {
  if (o0.maps.empty()) return;
  receipt::HashCache* hc = hashes ? hashes : &receipt::HashCache::shared();
  receipt::OriginV2 o = o0;
  if (o.hash.empty()) o.hash = hc->get(file);
  if (o.hash.empty()) return;
  std::map<std::string, std::string> byHash;
  for (SourceMap& m : o.maps)
    if (!m.sourceHash.empty()) byHash[m.source] = m.sourceHash, m.source = "sha256:" + m.sourceHash;
  const auto named = [&](std::string& p) {
    if (auto it = byHash.find(p); it != byHash.end()) p = "sha256:" + it->second;
  };
  named(o.v1.source);
  for (std::string& s : o.v1.sources) named(s);
  receipt::Saved s = receipt::savedFromJson(song.trackReceipt);
  const receipt::Saved before = s;
  s.origins[o.hash] = receipt::tableOrigin(o);
  // The sources' own names (a store download's name says which song it is), kept by hash.
  for (const SourceMap& m : o.maps)
    if (!m.sourceHash.empty() && !m.sourceName.empty() && receipt::parseName(m.sourceName).tracklib) s.names[m.sourceHash] = m.sourceName;
  if (s == before) return;
  song.trackReceipt = receipt::savedToJson(s);
}

bool rememberFile(Song& song, const std::string& file, receipt::HashCache* hashes) {
  receipt::OriginV2 o;
  if (!receipt::readOriginV2(file, o) || o.version < 2 || o.maps.empty()) return false;
  const std::string before = song.trackReceipt;
  remember(song, file, o, hashes);
  return song.trackReceipt != before;
}

}  // namespace gl::prov
