// Gridline — K-91: the project's ARA 2 documents (see AraSession.h).
#include "AraSession.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include "../../core/Arrangements.h"
#include "../../core/ClipGain.h"
#include "../../core/ClipRate.h"
#include "../../core/Fades.h"
#include "../../core/Harmony.h"
#include "../../core/NoteTools.h"
#include "../../core/PluginInfo.h"
#include "../../core/PluginParams.h"
#include "../../core/TimeWarp.h"
#include "../../core/UpdateVerify.h"
#include "../../engine/ClipOps.h"
#include "../../engine/ClipSource.h"
#include "../../engine/Dsp.h"
#include "../HostedPlugins.h"
#include "../PluginPrefs.h"
#include "../PluginScan.h"
#include "AraSdk.h"

namespace gl::host::ara {

const char* docStateName(DocState s) {
  switch (s) {
    case DocState::Off: return "starting";
    case DocState::Ready: return "ready";
    case DocState::Missing: return "not installed";
    case DocState::Sandboxed: return "sandboxed";
    case DocState::NotAra: return "no ARA";
    case DocState::Failed: return "failed";
    case DocState::Waiting: return "waiting";
  }
  return "";
}

// ------------------------------------------------------------------ classes and clips ----

namespace {
// The formats whose backends speak ARA's companion APIs: VST3, CLAP and (macOS) Audio Units (K-465).
bool araFormat(const std::string& f) { return f == "vst3" || f == "clap" || f == "au"; }
}  // namespace

std::vector<std::shared_ptr<const HostedClass>> araClasses() {
  std::vector<std::shared_ptr<const HostedClass>> v;
  for (auto& c : hostedClasses())
    if (c && c->ara && araFormat(c->format)) v.push_back(c);
  std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a->name < b->name; });
  return v;
}

std::string classBlocker(const std::string& type) {
  auto cls = hostedClass(type);
  if (!cls) return "the plug-in is not installed on this computer";
  if (!araFormat(cls->format)) return "ARA is hosted for VST3, CLAP and Audio Unit plug-ins";
  if (!cls->ara) return "this plug-in offers no ARA 2";
  if (runsInSandbox(type))
    return "it runs in the sandbox, and ARA cannot cross the sandbox's process boundary: turn off Run in sandbox for it to edit clips";
  return {};
}

namespace {

const Clip* clipAnywhere(const Song& s, ObjectId id) {
  if (const Clip* c = s.clip(id)) return c;
  for (const auto& a : s.arrangements)
    for (const auto& c : a.playlist)
      if (c.id == id) return &c;
  return nullptr;
}

double param(const Channel& ch, int k, double d) {
  return k >= 0 && k < static_cast<int>(ch.plugin.params.size()) ? static_cast<double>(ch.plugin.params[static_cast<size_t>(k)]) : d;
}

// Why a clip cannot play through ARA (empty: it can), the source it plays (when it can).
std::string clipProblem(const Song& song, const Clip& c, ClipSource* srcOut, bool needReady) {
  if (c.kind != ClipKind::Audio) return "only audio clips can be edited in an ARA plug-in";
  const int ci = song.channelIndex(c.source);
  if (ci < 0) return "the clip has no sound";
  const Channel& ch = song.channels[static_cast<size_t>(ci)];
  if (inLiveArea(song, c)) return "clips in the Clips grid are launched by hand; ARA edits arrangement clips";
  const bool samplerRev = ch.plugin.type == "gl.sampler" && param(ch, pp::SmpReverse, 0) >= 0.5;
  if (c.reverse != samplerRev) return "the clip plays reversed (ARA plays audio forwards)";
  if (!c.warp.empty() && !warpIsIdentity(c.warp)) return "the clip is warped (remove its warp markers first)";
  ClipSource src = needReady ? clipSourceIfReady(ch) : clipSource(ch);
  if (!src.ok()) return needReady ? "the clip's audio is still loading" : "the clip's audio is missing";
  if (srcOut) *srcOut = std::move(src);
  return {};
}

std::string randomId(const char* prefix) {
  static std::mt19937_64 rng{std::random_device{}()};
  char b[32];
  std::snprintf(b, sizeof b, "%s%016llx", prefix, static_cast<unsigned long long>(rng()));
  return b;
}

std::map<const Sample*, std::pair<std::weak_ptr<const Sample>, std::string>>& idCache() {
  static auto* m = new std::map<const Sample*, std::pair<std::weak_ptr<const Sample>, std::string>>;
  return *m;
}

uint32_t rgbOf(uint32_t c) { return c & 0xFFFFFFu; }

int playlistIndex(const Song& s, ObjectId id) {
  for (size_t i = 0; i < s.playlist.size(); ++i)
    if (s.playlist[i].id == id) return static_cast<int>(i);
  return -1;
}

// The clip a region id (regionIdOf) belongs to; kNoId when it is not one.
ObjectId clipOfRegion(const std::string& id) {
  if (id.rfind("gl-clip-", 0) != 0) return kNoId;
  return static_cast<ObjectId>(std::strtoul(id.c_str() + 8, nullptr, 10));
}
std::string regionPrefix(ObjectId clip) { return "gl-clip-" + std::to_string(clip) + "-"; }

}  // namespace

std::string clipBlocker(const Song& song, ObjectId clip) {
  const Clip* c = song.clip(clip);
  if (!c) return "the clip is not in the arrangement";
  return clipProblem(song, *c, nullptr, false);
}

bool linkClip(Song& song, ObjectId clip, const HostedClass& cls, ObjectId cloneOf) {
  const Clip* c = song.clip(clip);
  if (!c || c->kind != ClipKind::Audio) return false;
  unlinkClip(song, clip);
  AraDoc* d = nullptr;
  for (auto& x : song.ara)
    if (x.type == cls.type) d = &x;
  if (!d) {
    song.ara.push_back({});
    d = &song.ara.back();
    d->type = cls.type;
  }
  d->name = cls.name;
  d->vendor = cls.vendor;
  AraLink l;
  l.clip = clip;
  l.modification = randomId("gl-mod-");
  if (cloneOf != kNoId)
    if (const AraLink* from = d->link(cloneOf)) l.modification += "~" + from->modification.substr(0, from->modification.find('~'));  // created as a copy of its edits
  d->links.push_back(std::move(l));
  return true;
}

bool unlinkClip(Song& song, ObjectId clip) {
  bool any = false;
  for (auto& d : song.ara) {
    const auto n = d.links.size();
    d.links.erase(std::remove_if(d.links.begin(), d.links.end(), [&](const AraLink& l) { return l.clip == clip; }), d.links.end());
    any = any || d.links.size() != n;
  }
  if (any) song.ara.erase(std::remove_if(song.ara.begin(), song.ara.end(), [](const AraDoc& d) { return d.links.empty(); }), song.ara.end());
  return any;
}

bool pruneLinks(Song& song) {
  bool any = false;
  for (auto& d : song.ara) {
    const auto n = d.links.size();
    d.links.erase(std::remove_if(d.links.begin(), d.links.end(), [&](const AraLink& l) { return !clipAnywhere(song, l.clip); }), d.links.end());
    any = any || d.links.size() != n;
  }
  const auto n = song.ara.size();
  song.ara.erase(std::remove_if(song.ara.begin(), song.ara.end(), [](const AraDoc& d) { return d.links.empty(); }), song.ara.end());
  return any || song.ara.size() != n;
}

// ------------------------------------------------------------------ the model ----

std::string sourceIdOf(const SamplePtr& s) {
  if (!s) return {};
  auto& cache = idCache();
  if (auto it = cache.find(s.get()); it != cache.end()) {
    if (it->second.first.lock() == s) return it->second.second;
    cache.erase(it);
  }
  // FNV-1a over the sample rate, the length and both channels' samples.
  uint64_t h = 1469598103934665603ull;
  auto mix = [&](const void* p, size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  };
  const double rate = s->sampleRate;
  const uint64_t frames = s->frames();
  mix(&rate, sizeof rate);
  mix(&frames, sizeof frames);
  mix(s->left.data(), s->left.size() * sizeof(float));
  if (!s->mono()) mix(s->right.data(), s->frames() * sizeof(float));
  char b[40];
  std::snprintf(b, sizeof b, "gl-src-%016llx", static_cast<unsigned long long>(h));
  if (cache.size() > 512) cache.clear();
  cache[s.get()] = {s, b};
  return b;
}

std::string regionIdOf(ObjectId clip, int pass) { return "gl-clip-" + std::to_string(clip) + "-" + std::to_string(pass); }

namespace {

// The key a song states at a key marker: root on the circle of fifths, the scale's intervals.
KeySignature keyOf(int pc, int scale, double quarters) {
  static const char* kNames[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};
  KeySignature k;
  pc = ((pc % 12) + 12) % 12;
  int f = (pc * 7) % 12;
  if (f > 6) f -= 12;
  k.root = f;
  const auto& sc = tools::scales();
  const int si = scale > 0 && scale < static_cast<int>(sc.size()) ? scale : (sc.size() > 1 ? 1 : 0);
  if (si < static_cast<int>(sc.size()))
    for (int st : sc[static_cast<size_t>(si)].steps) k.intervals[static_cast<size_t>(((st % 12) + 12) % 12)] = true;
  k.intervals[0] = true;
  k.name = std::string(kNames[pc]) + " " + (si < static_cast<int>(sc.size()) ? sc[static_cast<size_t>(si)].name : "");
  k.quarters = quarters;
  return k;
}

}  // namespace

std::vector<ChordEvent> songChords(const Song& song) {
  std::vector<ChordEvent> out;
  const double ppq = static_cast<double>(std::max(1, song.ppq));
  auto fifths = [](int pc) {  // circle of fifths index: C 0, G 1, F -1, F# 6
    int f = (((pc % 12) + 12) % 12 * 7) % 12;
    return f > 6 ? f - 12 : f;
  };
  // ARA writes flats and sharps as the music signs (U+266D, U+266F).
  auto araName = [](const std::string& sym) {
    std::string n;
    for (char ch : sym) {
      if (ch == '#') n += "\xE2\x99\xAF";
      else if (ch == 'b') n += "\xE2\x99\xAD";  // every lowercase b of a symbol is a flat (no word of it has one)
      else n += ch;
    }
    return n;
  };
  Tick prevEnd = -1;
  for (const auto& sp : harmony::resolvedChords(song.harmony)) {
    if (prevEnd >= 0 && sp.start > prevEnd) {  // a gap: the undefined chord
      ChordEvent gap;
      gap.quarters = static_cast<double>(prevEnd) / ppq;
      out.push_back(gap);
    }
    const HarmonyChord& c = *sp.chord;
    ChordEvent e;
    e.root = fifths(c.spell.root);
    e.bass = fifths(c.spell.bass >= 0 ? c.spell.bass : c.spell.root);
    for (int st : harmony::tones(c.spell)) e.intervals[static_cast<size_t>(st % 12)] = true;
    e.name = araName(c.symbol());
    e.quarters = static_cast<double>(sp.start) / ppq;
    if (!out.empty() && out.back().quarters >= e.quarters - 1e-9) out.back() = e;  // ARA: strictly rising positions
    else out.push_back(e);
    prevEnd = sp.end;
  }
  if (!out.empty()) {  // after the last chord: undefined
    ChordEvent end;
    end.quarters = static_cast<double>(prevEnd) / ppq;
    if (end.quarters > out.back().quarters + 1e-9) out.push_back(end);
  }
  return out;
}

Model makeModel(const Song& song, const AraDoc& doc, bool timestretch, std::map<ObjectId, std::string>* blocked, bool waitForAudio) {
  Model m;
  m.documentName = song.info.title.empty() ? "Gridline project" : song.info.title;
  TempoMap tm;
  tm.build(song);
  const double ppq = static_cast<double>(std::max(1, tm.ppq()));
  // ---- the musical context: tempo map, meters, keys (chords: setChordSource) ----
  m.context.name = m.documentName;
  for (const auto& sg : tm.segments()) {
    TempoEntry e{sg.sec, sg.tick / ppq};
    if (m.context.tempo.empty() || e.quarters > m.context.tempo.back().quarters + 1e-9) m.context.tempo.push_back(e);
  }
  if (m.context.tempo.empty()) m.context.tempo.push_back({0, 0});
  {
    const auto& last = tm.segments().empty() ? TempoMap::Seg{} : tm.segments().back();
    const TempoEntry& t = m.context.tempo.back();
    m.context.tempo.push_back({t.seconds + 60.0 / std::max(1.0, last.bpm), t.quarters + 1.0});  // ARA wants two points at least
  }
  m.context.bars.push_back({std::max(1, song.timeSigNum), std::max(1, song.timeSigDen), 0.0});
  std::vector<const Marker*> marks;
  for (const auto& mk : song.markers) marks.push_back(&mk);
  std::stable_sort(marks.begin(), marks.end(), [](const Marker* a, const Marker* b) { return a->pos < b->pos; });
  // Key changes: the key markers and the song's key track (K-102; at the same position the track's wins).
  struct KeyChange {
    Tick pos;
    int order;
    int root, scale;
  };
  std::vector<KeyChange> keyChanges;
  for (const Marker* mk : marks) {
    const double q = static_cast<double>(mk->pos) / ppq;
    if (mk->isMeter()) {
      BarSignature b{mk->timeSigNum, mk->timeSigDen, q};
      if (m.context.bars.back().quarters >= q - 1e-9) m.context.bars.back() = b;
      else m.context.bars.push_back(b);
    }
    if (mk->isKey()) keyChanges.push_back({mk->pos, 0, mk->keyRoot, mk->keyScale});
  }
  for (const HarmonyKey& hk : song.harmony.keys) keyChanges.push_back({hk.pos, 1, hk.root, hk.scale});
  std::stable_sort(keyChanges.begin(), keyChanges.end(),
                   [](const KeyChange& a, const KeyChange& b) { return a.pos != b.pos ? a.pos < b.pos : a.order < b.order; });
  for (const KeyChange& kc : keyChanges) {
    const double q = static_cast<double>(kc.pos) / ppq;
    KeySignature k = keyOf(kc.root, kc.scale, q);
    if (!m.context.keys.empty() && m.context.keys.back().quarters >= q - 1e-9) m.context.keys.back() = k;
    else m.context.keys.push_back(k);
  }
  // ---- clips ----
  const std::vector<ClipFades> none;
  std::set<std::string> sources;
  std::set<int> tracks;
  for (const AraLink& l : doc.links) {
    const Clip* c = song.clip(l.clip);
    if (!c) continue;  // in another arrangement, or deleted (kept for undo)
    if (c->muted) {
      if (blocked) (*blocked)[l.clip] = "the clip is muted";
      continue;
    }
    ClipSource src;
    std::string why = clipProblem(song, *c, &src, !waitForAudio);
    const std::vector<Clip> passes = why.empty() ? (c->loop ? audioLoopPasses(song, *c, tm) : std::vector<Clip>{*c}) : std::vector<Clip>{};
    std::vector<RegionDesc> regs;
    for (size_t k = 0; k < passes.size() && why.empty(); ++k) {
      double a = 0, b = 0;
      if (!clipWindow(src, false, passes[k], a, b) || b <= a) {
        why = "the clip plays no audio";
        break;
      }
      const Tick end = passes[k].start + song.clipLength(passes[k]);
      RegionDesc r;
      r.id = regionIdOf(c->id, static_cast<int>(k));
      r.sequence = "gl-track-" + std::to_string(c->track);
      r.playStart = tm.secondsAt(static_cast<double>(passes[k].start));
      r.playDuration = tm.secondsAt(static_cast<double>(end)) - r.playStart;
      // The source span the clip plays (as the engine plays it, Program.cpp compileAudioClip): its speed,
      // or the tempo it follows; the clip may end before its window does.
      const Channel& ch = song.channels[static_cast<size_t>(song.channelIndex(c->source))];
      const ClipRate rate = clipRate(ch, passes[k]);
      double played = r.playDuration * rate.speed;
      if (passes[k].syncBpm > 0)
        played = static_cast<double>(end - passes[k].start) * 60.0 / (passes[k].syncBpm * std::max(1, song.ppq)) / rate.timeFactor;
      const double ownPitch = rate.resample ? rate.pitch / std::max(1e-9, rate.speed) : rate.pitch;
      if (std::fabs(ownPitch - 1.0) > 1e-6 || ch.transpose != 0 || ch.pitchCents != 0 || ch.fine != 0) {
        why = "the clip or its channel is pitched (pitch it in the plug-in instead)";
        break;
      }
      r.modStart = a;
      r.modDuration = std::min(b - a, played);
      r.timestretch = std::fabs(r.playDuration - r.modDuration) > 1e-6;
      if (r.timestretch && !timestretch) {
        why = "the clip plays at another speed and this plug-in cannot stretch audio";
        break;
      }
      if (r.playDuration <= 0) {
        why = "the clip is empty";
        break;
      }
      r.name = c->name;
      if (c->track >= 0 && c->track < static_cast<int>(song.tracks.size())) r.color = rgbOf(song.tracks[static_cast<size_t>(c->track)].color);
      regs.push_back(std::move(r));
    }
    if (!why.empty()) {
      if (blocked) (*blocked)[l.clip] = why;
      continue;
    }
    const std::string sid = sourceIdOf(src.sample);
    if (sources.insert(sid).second) {
      const int ci = song.channelIndex(c->source);
      m.sources.push_back({sid, song.channels[static_cast<size_t>(ci)].name, src.sample});
    }
    ModificationDesc md;
    // The plug-in's edits apply to this audio: another sample on the channel is another modification.
    const std::string own = l.modification.substr(0, l.modification.find('~'));
    md.id = own + "@" + sid.substr(sid.size() > 8 ? sid.size() - 8 : 0);
    md.source = sid;
    md.name = c->name.empty() ? song.channels[static_cast<size_t>(song.channelIndex(c->source))].name : c->name;
    if (const auto t = l.modification.find('~'); t != std::string::npos) {
      const std::string from = l.modification.substr(t + 1);
      for (const ModificationDesc& o : m.modifications)
        if (o.id.rfind(from + "@", 0) == 0) md.cloneOf = o.id;
    }
    for (auto& r : regs) r.modification = md.id;
    m.modifications.push_back(std::move(md));
    tracks.insert(c->track);
    for (auto& r : regs) m.regions.push_back(std::move(r));
  }
  for (int t : tracks) {
    SequenceDesc sq;
    sq.id = "gl-track-" + std::to_string(t);
    sq.order = t;
    if (t >= 0 && t < static_cast<int>(song.tracks.size())) {
      sq.name = playlistTrackName(song, static_cast<size_t>(t));
      sq.color = rgbOf(song.tracks[static_cast<size_t>(t)].color);
    } else {
      sq.name = "Track " + std::to_string(t + 1);
    }
    m.sequences.push_back(std::move(sq));
  }
  return m;
}

std::string encodeArchive(const std::string& bytes) {
  return "ara1:" + update::base64Encode(std::vector<uint8_t>(bytes.begin(), bytes.end()));
}

bool decodeArchive(const std::string& text, std::string& bytes) {
  bytes.clear();
  if (text.rfind("ara1:", 0) != 0) return false;
  std::vector<uint8_t> v;
  if (!update::base64Decode(text.substr(5), v)) return false;
  bytes.assign(v.begin(), v.end());
  return true;
}

// ------------------------------------------------------------------ the session ----

struct Session::Entry {
  std::string type, name;
  DocState state = DocState::Off;
  std::string message;
  std::unique_ptr<Backend> host;       // gave the factory (keeps the module loaded); the editor once one is wanted
  std::unique_ptr<Instance> editor;    // bound with the editor view role
  std::unique_ptr<Document> doc;
  std::string archive;                 // the archive text the document holds (as the song keeps it)
  bool timestretch = false;
  std::map<ObjectId, std::string> blocked;
  std::set<ObjectId> playable;
  std::map<ObjectId, std::shared_ptr<Box>> live;  // the playback renderer of each clip (live builds)
  double changedAt = -1;
  uint64_t classGen = 0;
  bool captured = false;  // K-465: an archive was handed out since this document was made
  ~Entry() {
    live.clear();
    editor.reset();
    doc.reset();
    host.reset();
  }
};

namespace {
struct Grave {
  std::unique_ptr<Instance> inst;
  std::shared_ptr<Session::Entry> entry;
};
std::mutex& graveLock() {
  static auto* m = new std::mutex;
  return *m;
}
std::vector<Grave>& graves() {
  static auto* v = new std::vector<Grave>;
  return *v;
}
}  // namespace

// A plug-in instance playing one clip's regions. Released from any thread but the audio thread
// (programs retire on the UI thread, a render's on its worker): the instance itself is destroyed on
// the UI thread (Session::collect).
namespace {
// An entry leaves the session: its renderers stay with the programs that hold them (and keep its
// document alive until those are released); the session's own references and the editor go now.
std::function<void(const std::string&)>& editorCloseHook() {
  static auto* f = new std::function<void(const std::string&)>;
  return *f;
}
void retire(const std::shared_ptr<Session::Entry>& e) {
  if (!e) return;
  e->live.clear();
  if (e->editor && editorCloseHook()) editorCloseHook()(e->type);
  e->editor.reset();
}
}  // namespace

void Session::setEditorCloseHook(std::function<void(const std::string& type)> fn) { editorCloseHook() = std::move(fn); }

struct Session::Box {
  std::shared_ptr<Entry> entry;
  std::unique_ptr<Instance> inst;
  std::vector<std::string> regions;
  double sr = 0;
  int maxBlock = 0;
  bool offline = false;
  ~Box() {
    std::lock_guard<std::mutex> lk(graveLock());
    graves().push_back({std::move(inst), std::move(entry)});
  }
};

namespace {

// The clips of one channel that play through ARA, each through its own instance.
class ClipsRenderer final : public ExternalClipRenderer {
 public:
  struct Item {
    std::shared_ptr<Session::Box> box;
    double start = 0, dur = 0;
    double gain = 1, panL = 1, panR = 1;
    double fin = 0, fout = 0, nIn = 0, nOut = 0;
    bool linearIn = false, linearOut = false;  // K-465: the 2 ms edge declick (no fade of its own), linear as the engine's
    FadeLaw lawIn, lawOut;
    int track = -1;
  };
  ClipsRenderer(std::vector<Item> items, double sr, int maxBlock) : items_(std::move(items)), sr_(sr) {
    tl_.assign(static_cast<size_t>(std::max(1, maxBlock)), 0.f);
    tr_.assign(static_cast<size_t>(std::max(1, maxBlock)), 0.f);
  }
  void render(int n, double sec, double tempo, double quarters, int tsNum, int tsDen, bool playing, bool offline, const uint8_t* skipTrack,
              float* L, float* R) override {
    if (n <= 0 || n > static_cast<int>(tl_.size())) return;
    RenderClock clk;
    clk.songSeconds = sec;
    clk.playing = playing;
    clk.tempo = tempo;
    clk.quarters = quarters;
    clk.tsNum = tsNum, clk.tsDen = tsDen;
    clk.offline = offline;
    const double blockEnd = sec + static_cast<double>(n) / sr_;
    for (Item& it : items_) {
      if (!it.box || !it.box->inst) continue;
      // Playing: only the clip's span sounds (the instance still runs elsewhere: its tails, its state).
      std::fill(tl_.begin(), tl_.begin() + n, 0.f);
      std::fill(tr_.begin(), tr_.begin() + n, 0.f);
      if (!it.box->inst->render(n, clk, tl_.data(), tr_.data())) continue;
      const bool skip = skipTrack && it.track >= 0 && it.track < kMaxPlaylistTracks && skipTrack[it.track] != 0;
      if (!playing) {  // stopped: the plug-in's own preview (its editor auditions), at the clip's level
        if (skip) continue;
        for (int i = 0; i < n; ++i) {
          L[i] += tl_[static_cast<size_t>(i)] * static_cast<float>(it.gain * it.panL);
          R[i] += tr_[static_cast<size_t>(i)] * static_cast<float>(it.gain * it.panR);
        }
        continue;
      }
      if (skip || blockEnd <= it.start || sec >= it.start + it.dur) continue;
      for (int i = 0; i < n; ++i) {
        const double u = sec + static_cast<double>(i) / sr_ - it.start;
        if (u < 0 || u >= it.dur) continue;
        double g = it.gain;
        if (it.fin > 0 && u < it.fin) g *= it.linearIn ? std::max(0.0, u / it.fin) : it.lawIn.gain(fadeProgressIn(u * sr_, it.nIn));
        const double rest = it.dur - u;
        if (it.fout > 0 && rest < it.fout) g *= it.linearOut ? std::max(0.0, rest / it.fout) : it.lawOut.gain(fadeProgressOut(rest * sr_, it.nOut));
        L[i] += tl_[static_cast<size_t>(i)] * static_cast<float>(g * it.panL);
        R[i] += tr_[static_cast<size_t>(i)] * static_cast<float>(g * it.panR);
      }
    }
  }

 private:
  std::vector<Item> items_;
  std::vector<float> tl_, tr_;
  double sr_ = 48000;
};

}  // namespace

Session& Session::instance() {
  static Session* s = new Session;
  return *s;
}

void Session::install() {
  installed_ = true;
  setExternalClipProvider(this);
  std::lock_guard<std::recursive_mutex> lk(mu_);
  if (!chords_) chords_ = songChords;  // K-102: the song's chord track
}

void Session::uninstall() {
  installed_ = false;
  if (externalClipProvider() == this) setExternalClipProvider(nullptr);
}

void Session::setChordSource(std::function<std::vector<ChordEvent>(const Song&)> fn) {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  chords_ = std::move(fn);
}

void Session::collect() {
  std::vector<Grave> g;
  {
    std::lock_guard<std::mutex> lk(graveLock());
    g.swap(graves());
  }
  for (auto& x : g) x.inst.reset();  // before its document (each grave holds the entry)
  g.clear();
}

void Session::startEntry(const Song& song, const AraDoc& d, Entry& e, bool waitForAudio) {
  e.type = d.type;
  e.name = d.name;
  e.classGen = hostedClassesGeneration();
  auto fail = [&](DocState s, const std::string& why) {
    e.state = s;
    e.message = why;
  };
  auto cls = hostedClass(d.type);
  if (!cls) return fail(DocState::Missing, (d.name.empty() ? std::string("The plug-in") : d.name) + " is not installed here: its clips play unedited");
  e.name = cls->name;
  if (std::string why = classBlocker(d.type); !why.empty()) return fail(cls->ara ? DocState::Sandboxed : DocState::NotAra, cls->name + ": " + why);
  if (isPendingPluginData(d.archive)) return fail(DocState::Waiting, cls->name + ": its edits are still arriving from a collaborator");
  std::string err;
  e.host = createBackend(cls->format, cls->bundle, cls->uid, &err);
  if (!e.host) return fail(DocState::Failed, cls->name + " could not be loaded" + (err.empty() ? "" : ": " + err));
  const void* factory = e.host->araFactory();
  if (!factory) return fail(DocState::NotAra, cls->name + ": this build of the plug-in offers no ARA 2 document controller");
  // Leaving the program: every document goes before the plug-in's library does, so each factory's ARA is
  // uninitialised as ARA requires. Registered after the library has loaded: exit handlers run newest first,
  // so this runs before the library's own static destructors. Once per plug-in library.
  static std::set<const void*> exitHooked;
  if (exitHooked.insert(factory).second) std::atexit([] { Session::instance().reset(); });
  e.doc = Document::create(factory, song.info.title, &err);
  if (!e.doc) return fail(DocState::Failed, cls->name + " refused the ARA document" + (err.empty() ? "" : ": " + err));
  e.timestretch = e.doc->factory().timestretch;
  e.blocked.clear();
  Model m = makeModel(song, d, e.timestretch, &e.blocked, waitForAudio);
  if (chords_) {
    m.context.chords = chords_(song);
    m.context.hasChords = !m.context.chords.empty();  // K-102: a song without chords states none
  }
  if (!d.archive.empty()) {
    std::string bytes;
    if (!decodeArchive(d.archive, bytes) || !e.doc->restore(bytes, m, &err)) {
      e.doc.reset();
      return fail(DocState::Failed, cls->name + " could not restore its saved edits" + (err.empty() ? "" : ": " + err) +
                                        " (they stay in the project untouched)");
    }
  } else if (!e.doc->sync(m)) {
    e.message = cls->name + ": some clips could not be added to its document";
  }
  e.archive = d.archive;
  e.playable.clear();
  for (const auto& r : e.doc->model().regions) e.playable.insert(clipOfRegion(r.id));
  e.state = DocState::Ready;
  ++gen_;
}

void Session::syncEntry(const Song& song, const AraDoc& d, Entry& e, bool merge) {
  if (e.state != DocState::Ready || !e.doc) return;
  std::map<ObjectId, std::string> blocked;
  Model m = makeModel(song, d, e.timestretch, &blocked, merge);
  if (chords_) {
    m.context.chords = chords_(song);
    m.context.hasChords = !m.context.chords.empty();  // K-102: a song without chords states none
  }
  if (merge) {  // a render's song (a part of the project): the document keeps the rest
    const Model& cur = e.doc->model();
    Model u = cur;
    auto addAll = [](auto& to, const auto& from) {
      for (const auto& x : from) {
        bool have = false;
        for (const auto& y : to) have = have || y.id == x.id;
        if (!have) to.push_back(x);
      }
    };
    addAll(u.sequences, m.sequences);
    addAll(u.sources, m.sources);
    addAll(u.modifications, m.modifications);
    for (const auto& r : m.regions) {
      bool have = false;
      for (auto& y : u.regions)
        if (y.id == r.id) have = true, y = r;
      if (!have) u.regions.push_back(r);
    }
    m = std::move(u);
  } else {
    e.blocked = std::move(blocked);
  }
  e.doc->sync(m);
  std::set<ObjectId> playable;
  for (const auto& r : e.doc->model().regions) playable.insert(clipOfRegion(r.id));
  if (merge) {
    e.playable.insert(playable.begin(), playable.end());
    return;
  }
  if (playable != e.playable) ++gen_;
  e.playable = std::move(playable);
  for (auto it = e.live.begin(); it != e.live.end();)  // clips that left: their renderers go once no program holds them
    it = e.playable.count(it->first) ? std::next(it) : e.live.erase(it);
}

void Session::beginBuild(const Song& song, bool offline) {
  callOnUiThreadForRender([&] {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    collect();
    for (const AraDoc& d : song.ara) {
      auto it = entries_.find(d.type);
      const bool restart = it == entries_.end() || (!offline && it->second->state == DocState::Ready && d.archive != it->second->archive) ||
                           (it->second->state != DocState::Ready && it->second->classGen != hostedClassesGeneration()) ||
                           (it->second->state == DocState::Waiting && !isPendingPluginData(d.archive));
      if (restart) {
        auto e = std::make_shared<Entry>();
        if (it != entries_.end()) retire(it->second);
        startEntry(song, d, *e, offline);
        entries_[d.type] = e;
        continue;
      }
      syncEntry(song, d, *it->second, offline);
    }
  });
}

bool Session::rendersClip(const Song& song, ObjectId clip) {
  const AraDoc* d = song.araDocOf(clip);
  if (!d) return false;
  std::lock_guard<std::recursive_mutex> lk(mu_);
  auto it = entries_.find(d->type);
  return it != entries_.end() && it->second->state == DocState::Ready && it->second->playable.count(clip) != 0;
}

std::shared_ptr<Session::Box> Session::playbackBox(Entry& e, const std::shared_ptr<Entry>& keep, ObjectId clip, const std::vector<std::string>& regions,
                                                   double sr, int maxBlock, bool offline) {
  if (!offline)
    if (auto it = e.live.find(clip); it != e.live.end()) {
      Box& b = *it->second;
      if (b.sr == sr && b.maxBlock == maxBlock && b.inst) {
        if (b.regions != regions && b.inst->setRegions(regions)) b.regions = regions;
        if (b.regions == regions) return it->second;
      }
      e.live.erase(it);
    }
  auto cls = hostedClass(e.type);
  if (!cls) return nullptr;
  std::string err;
  std::unique_ptr<Backend> be = createBackend(cls->format, cls->bundle, cls->uid, &err);
  if (!be) return nullptr;
  if (offline) be->setOffline(true);
  auto inst = e.doc->bind(std::move(be), Instance::kPlaybackRenderer | Instance::kEditorRenderer, &err);
  if (!inst || !inst->prepare(sr, maxBlock) || !inst->setRegions(regions)) {
    if (inst) {
      std::lock_guard<std::mutex> lk(graveLock());
      graves().push_back({std::move(inst), keep});
    }
    return nullptr;
  }
  auto box = std::make_shared<Box>();
  box->entry = keep;
  box->inst = std::move(inst);
  box->regions = regions;
  box->sr = sr, box->maxBlock = maxBlock, box->offline = offline;
  ++made_;
  if (offline) ++madeOffline_;
  if (!offline) e.live[clip] = box;
  return box;
}

std::shared_ptr<ExternalClipRenderer> Session::rendererFor(const Song& song, ObjectId channel, const std::vector<ObjectId>& clips, double sampleRate,
                                                           int maxBlock, bool offline) {
  (void)channel;
  std::shared_ptr<ExternalClipRenderer> out;
  callOnUiThreadForRender([&] {
    std::lock_guard<std::recursive_mutex> lk(mu_);
    TempoMap tm;
    tm.build(song);
    const std::vector<ClipFades> fades = resolveAllFades(song, tm);
    std::vector<ClipsRenderer::Item> items;
    for (ObjectId id : clips) {
      const AraDoc* d = song.araDocOf(id);
      const int pi = playlistIndex(song, id);
      if (!d || pi < 0) continue;
      auto it = entries_.find(d->type);
      if (it == entries_.end() || it->second->state != DocState::Ready) continue;
      Entry& e = *it->second;
      std::vector<std::string> regions;
      double firstStart = -1, lastEnd = 0, srcEnd = 0;
      for (const auto& r : e.doc->model().regions)
        if (r.id.rfind(regionPrefix(id), 0) == 0) {
          regions.push_back(r.id);
          if (firstStart < 0) firstStart = r.modStart;
          lastEnd = r.modStart + r.modDuration;
          for (const auto& sd : e.doc->model().sources)
            for (const auto& md : e.doc->model().modifications)
              if (md.id == r.modification && sd.id == md.source && sd.sample)
                srcEnd = static_cast<double>(sd.sample->frames()) / std::max(1.0, sd.sample->sampleRate);
        }
      if (regions.empty()) continue;
      auto box = playbackBox(e, it->second, id, regions, sampleRate, maxBlock, offline);
      if (!box) continue;
      const Clip& c = song.playlist[static_cast<size_t>(pi)];
      ClipsRenderer::Item item;
      item.box = std::move(box);
      item.start = tm.secondsAt(static_cast<double>(c.start));
      item.dur = tm.secondsAt(static_cast<double>(c.start + song.clipLength(c))) - item.start;
      item.gain = clipgain::playGain(c.gain);
      dsp::panGains(std::clamp(static_cast<double>(c.pan), -1.0, 1.0), item.panL, item.panR);
      const ClipFades& f = fades[static_cast<size_t>(pi)];
      item.fin = f.in.len, item.fout = f.out.len;
      // K-465: where the clip cuts into its audio and has no fade, the engine's 2 ms declick (J-43: the
      // clip's declick modes: 2 never, 1 / 3 always), so an unedited clip sounds as Gridline plays it.
      constexpr double kDeclick = 0.002;
      const bool dIn = c.fadeInDeclick == 2 ? false : c.fadeInDeclick == 1 || c.fadeInDeclick == 3 || firstStart > 1e-9;
      double winEnd = srcEnd;  // the end of the clip's audio window (the engine's cutEnd compares with it)
      if (const int ci = song.channelIndex(c.source); ci >= 0) {
        const ClipSource cs = clipSourceIfReady(song.channels[static_cast<size_t>(ci)]);
        double wa = 0, wb = 0;
        if (cs.ok() && clipWindow(cs, false, c, wa, wb)) winEnd = wb;
      }
      const bool dOut = c.fadeOutDeclick == 2 ? false : c.fadeOutDeclick == 1 || c.fadeOutDeclick == 3 || lastEnd < winEnd - 1e-6;
      if (item.fin <= 0 && dIn) item.fin = kDeclick, item.linearIn = true;
      if (item.fout <= 0 && dOut) item.fout = kDeclick, item.linearOut = true;
      item.nIn = fadeSamples(f.in.len, sampleRate), item.nOut = fadeSamples(f.out.len, sampleRate);
      item.lawIn = FadeLaw::make(f.in.shape, f.in.tension);
      item.lawOut = FadeLaw::make(f.out.shape, f.out.tension);
      item.track = c.track;
      items.push_back(std::move(item));
    }
    if (!items.empty()) out = std::make_shared<ClipsRenderer>(std::move(items), sampleRate, maxBlock);
  });
  return out;
}

void Session::updateOne(const Song& song, const AraDoc& d, double now, std::vector<ArchiveUpdate>& out) {
  auto it = entries_.find(d.type);
  if (it == entries_.end()) {
    auto e = std::make_shared<Entry>();
    startEntry(song, d, *e, false);
    entries_[d.type] = e;
    return;
  }
  Entry& e = *it->second;
  const bool retry = (e.state != DocState::Ready && e.classGen != hostedClassesGeneration()) ||
                     (e.state == DocState::Waiting && !isPendingPluginData(d.archive)) ||
                     (e.state == DocState::Ready && d.archive != e.archive);  // undo, redo, a collaborator's edit
  if (retry) {
    auto fresh = std::make_shared<Entry>();
    retire(it->second);
    startEntry(song, d, *fresh, false);
    entries_[d.type] = fresh;
    return;
  }
  if (e.state != DocState::Ready) return;
  e.doc->idle();
  if (e.editor && e.editor->backend()) e.editor->backend()->idle();
  if (e.doc->dataChanged()) {
    if (e.changedAt < 0) e.changedAt = now;
    if (now - e.changedAt >= 0.75) {  // the plug-in's edits since the last capture: one archive
      std::string bytes;
      if (e.doc->store(bytes)) {
        std::string text = encodeArchive(bytes);
        if (text != e.archive) {
          e.archive = text;
          out.push_back({e.type, std::move(text), !e.captured});
          e.captured = true;
        }
      }
      e.changedAt = -1;
    }
  }
}

std::vector<Session::ArchiveUpdate> Session::update(const Song& song, double now) {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  collect();
  std::vector<ArchiveUpdate> out;
  for (const AraDoc& d : song.ara) updateOne(song, d, now, out);
  for (auto it = entries_.begin(); it != entries_.end();) {  // documents the song no longer has
    bool used = false;
    for (const AraDoc& d : song.ara) used = used || d.type == it->first;
    if (used) {
      ++it;
    } else {
      retire(it->second);
      it = entries_.erase(it);
      ++gen_;
    }
  }
  return out;
}

std::vector<Session::ArchiveUpdate> Session::flush() {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  std::vector<ArchiveUpdate> out;
  for (auto& [type, e] : entries_) {
    if (e->state != DocState::Ready || !e->doc) continue;
    e->doc->idle();
    if (!e->doc->dataChanged()) continue;
    std::string bytes;
    if (!e->doc->store(bytes)) continue;
    std::string text = encodeArchive(bytes);
    e->changedAt = -1;
    if (text == e->archive) continue;
    e->archive = text;
    out.push_back({type, std::move(text), !e->captured});
    e->captured = true;
  }
  return out;
}

void Session::reset() {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  for (auto& [t, e] : entries_) retire(e);
  entries_.clear();
  collect();
  ++gen_;
}

std::vector<DocInfo> Session::infos() const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  std::vector<DocInfo> v;
  for (const auto& [type, e] : entries_) v.push_back(info(type));
  return v;
}

DocInfo Session::info(const std::string& type) const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  DocInfo i;
  i.type = type;
  auto it = entries_.find(type);
  if (it == entries_.end()) {
    if (auto cls = hostedClass(type)) i.name = cls->name;
    return i;
  }
  const Entry& e = *it->second;
  i.name = e.name;
  i.state = e.state;
  i.message = e.message;
  i.clips = static_cast<int>(e.playable.size());
  if (e.doc)
    for (const auto& s : e.doc->model().sources) {
      const auto st = e.doc->sourceStatus(s.id);
      if (st.analysing) {
        i.analysing = true;
        i.progress = std::max(i.progress, st.progress);
      }
    }
  return i;
}

DocInfo Session::clipInfo(const Song& song, ObjectId clip) const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  const AraDoc* d = song.araDocOf(clip);
  if (!d) return {};
  DocInfo i = info(d->type);
  if (i.name.empty()) i.name = d->name;
  auto it = entries_.find(d->type);
  if (it != entries_.end() && i.state == DocState::Ready) {
    if (auto b = it->second->blocked.find(clip); b != it->second->blocked.end()) {
      i.state = DocState::Failed;
      i.message = i.name + " cannot play this clip now: " + b->second + " (it plays unedited)";
    }
  }
  return i;
}

uint64_t Session::generation() const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  return gen_;
}

int Session::liveInstances() const {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  int n = 0;
  for (const auto& [t, e] : entries_) n += static_cast<int>(e->live.size());
  return n;
}

Document* Session::document(const std::string& type) {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  auto it = entries_.find(type);
  return it != entries_.end() && it->second->state == DocState::Ready ? it->second->doc.get() : nullptr;
}

Backend* Session::editorFor(const std::string& type, const std::vector<ObjectId>& select, std::string* err) {
  std::lock_guard<std::recursive_mutex> lk(mu_);
  auto it = entries_.find(type);
  if (it == entries_.end() || it->second->state != DocState::Ready) {
    if (err) *err = it == entries_.end() ? "the plug-in's document is not open" : it->second->message;
    return nullptr;
  }
  Entry& e = *it->second;
  if (!e.editor) {
    if (!e.host) {
      if (err) *err = "the plug-in is not loaded";
      return nullptr;
    }
    e.editor = e.doc->bind(std::move(e.host), Instance::kEditorView, err);
    if (!e.editor) return nullptr;
  }
  std::vector<std::string> regs;
  for (ObjectId c : select)
    for (const auto& r : e.doc->model().regions)
      if (r.id.rfind(regionPrefix(c), 0) == 0) regs.push_back(r.id);
  e.editor->notifySelection(regs);
  return e.editor->backend();
}

}  // namespace gl::host::ara
