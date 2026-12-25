// Gridline - Scribe in the song (K-84 phase 5). See ScribeLink.h.
#include "ScribeLink.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include "../ProvenanceRender.h"
#include "../../core/Automation.h"
#include "../../core/ClipRate.h"
#include "../../core/Platform.h"
#include "../../core/SerialWorker.h"
#include "../../core/Sha256.h"
#include "../../core/Song.h"
#include "../Export.h"
#include "AnalysisFile.h"
#include "AnalysisWorker.h"
#include "CurveRender.h"
#include "PolyAnalysis.h"
#include "ScribeEngine.h"
#include "../../core/ClampSafe.h"

namespace fs = std::filesystem;

namespace gl::pitch::link {

namespace {

uint64_t fnvText(const std::string& s) { return fnv1a64(s.data(), s.size()); }

std::string hex16(uint64_t v) {
  char b[24];
  std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(v));
  return b;
}

bool readBytes(const std::string& path, std::vector<uint8_t>& out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end);
  const std::streamoff n = f.tellg();
  if (n <= 0 || n > (std::streamoff(1) << 31)) return false;
  f.seekg(0, std::ios::beg);
  out.resize(static_cast<size_t>(n));
  f.read(reinterpret_cast<char*>(out.data()), n);
  return static_cast<bool>(f);
}

bool writeBytesAtomic(const std::string& path, const std::vector<uint8_t>& b) {
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  const std::string tmp = path + ".part";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    if (!f) return false;
  }
  fs::rename(tmp, path, ec);
  if (ec) fs::remove(tmp, ec);
  return !ec;
}

bool fileExists(const std::string& p) {
  std::error_code ec;
  return !p.empty() && fs::is_regular_file(p, ec);
}

// "Audio/<64 hex>.glpitch": the only shared names the service reads or writes.
bool safeSharedName(const std::string& rel) {
  if (rel.rfind("Audio/", 0) != 0) return false;
  const std::string f = rel.substr(6);
  if (f.size() != 64 + 8 || f.compare(64, 8, ".glpitch") != 0) return false;
  for (size_t i = 0; i < 64; ++i) {
    const char c = f[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
  }
  return true;
}

MelodicSettings settingsOf(const scribe::AnalysisRef& a) {
  MelodicSettings s;
  s.fminHz = std::clamp(a.lo, 30.0, 2000.0);
  s.fmaxHz = gl::clampSafe(a.hi, s.fminHz * 1.5, 4000.0);
  s.sensitivity = std::clamp(a.sensitivity, 0.0, 1.0);
  s.mode = a.mode == "polyphonic" ? 1 : 0;  // (K-470 K6: chords and parts)
  return s;
}

std::shared_ptr<const std::vector<std::vector<float>>> channelsOf(const Sample& s) {
  auto out = std::make_shared<std::vector<std::vector<float>>>();
  out->push_back(s.left);
  if (!s.mono()) {
    std::vector<float> r(s.frames());
    for (size_t i = 0; i < r.size(); ++i) r[i] = s.right[i];
    out->push_back(std::move(r));
  }
  return out;
}

std::shared_ptr<const std::vector<float>> monoOf(const Sample& s) {
  auto m = std::make_shared<std::vector<float>>(s.frames());
  if (s.mono()) {
    std::copy(s.left.begin(), s.left.end(), m->begin());
  } else {
    for (size_t i = 0; i < m->size(); ++i) (*m)[i] = 0.5f * (s.left[i] + s.right[i]);
  }
  return m;
}

bool writeTake(const std::string& path, const std::vector<std::vector<float>>& take, double sr) {
  if (take.empty() || take[0].empty()) return false;
  AudioBuffer buf(take.size() == 1 ? 1 : 2, take[0].size());
  for (size_t c = 0; c < buf.channels; ++c) std::copy(take[c].begin(), take[c].end(), buf.data.begin() + static_cast<std::ptrdiff_t>(c * buf.frames));
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  const std::string tmp = path + ".part.wav";
  if (!writeWavFile(tmp, buf, static_cast<int>(std::lround(sr)), 32)) return false;  // origin: caller (the take's map is written by its caller)
  fs::rename(tmp, path, ec);
  if (ec) fs::remove(tmp, ec);
  return !ec;
}

// The take's sample when it fits the source (same length and rate), else null.
SamplePtr fitting(SamplePtr t, const SamplePtr& src) {
  if (!t || !src || t->frames() != src->frames() || std::fabs(t->sampleRate - src->sampleRate) > 1e-6) return nullptr;
  return t;
}

}  // namespace

// ---------------------------------------------------------------- the link's text ----
bool parseClipLink(const std::string& text, ClipLink& out) {
  Json j;
  if (text.empty() || !jsonParse(text, j) || !j.is(Json::Type::Object)) return false;
  out = ClipLink{};
  if (const Json* m = j.find("model"); m && m->is(Json::Type::Object)) out.model = *m;
  else out.model = Json::makeObject();
  out.bypass = j.num("bypass", 0) != 0;
  return true;
}

std::string clipLinkText(const ClipLink& l) {
  Json j = Json::makeObject();
  j.object["model"] = l.model.is(Json::Type::Object) ? l.model : Json::makeObject();
  if (l.bypass) j.object["bypass"] = Json::makeNumber(1);
  return jsonCompact(j);
}

std::string clipLinkText(const ClipLink& l, const scribe::Model& m) {
  ClipLink x = l;
  x.model = scribe::toJson(m);
  return clipLinkText(x);
}

std::string newClipLinkText() {
  ClipLink l;
  l.model = scribe::toJson(scribe::Model{});
  return clipLinkText(l);
}

bool clipModel(const std::string& text, scribe::Model& m, bool* bypass) {
  ClipLink l;
  if (!parseClipLink(text, l)) return false;
  if (bypass) *bypass = l.bypass;
  return scribe::fromJson(l.model, m);
}

bool modelNeutral(const scribe::Model& m) {
  if (m.notes.empty()) return true;
  if (!m.g.neutral()) return false;
  for (const scribe::NoteEdit& n : m.notes)
    if (!n.neutral()) return false;
  return true;
}

bool modelFits(const scribe::Model& m) { return jsonCompact(scribe::toJson(m)).size() <= kMaxModelBytes; }

std::string clipOwner(uint64_t clipId) { return "clip:" + std::to_string(clipId); }
std::string pluginOwner(const std::string& samplePath) { return "plug:" + samplePath; }
std::string pluginOwner(const std::string& samplePath, uint64_t channel) { return pluginOwner(samplePath) + "#" + std::to_string(channel); }

std::string soundId(const Sample& s) {
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](uint64_t v) {
    for (int k = 0; k < 8; ++k) {
      h ^= (v >> (8 * k)) & 0xFF;
      h *= 1099511628211ull;
    }
  };
  mix(static_cast<uint64_t>(s.frames()));
  mix(static_cast<uint64_t>(std::llround(s.sampleRate * 1000.0)));
  mix(s.mono() ? 1u : 2u);
  // Words of 32 bits at a time (FNV over the float bit patterns): a 5-minute stereo take in ~0.1 s.
  auto run = [&](const float* p, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      uint32_t b;
      std::memcpy(&b, p + i, 4);
      h = (h ^ b) * 1099511628211ull;
    }
  };
  run(s.left.data(), s.left.size());
  if (!s.mono()) {
    std::vector<float> r(s.frames());
    for (size_t i = 0; i < r.size(); ++i) r[i] = s.right[i];
    run(r.data(), r.size());
  }
  return hex16(h);
}

// ---------------------------------------------------------------- ops ----
namespace ops {

namespace {
bool picked(const std::vector<std::string>& ids, const std::string& id) { return ids.empty() || std::find(ids.begin(), ids.end(), id) != ids.end(); }
}  // namespace

void movePitch(scribe::Model& m, const std::vector<std::string>& ids, double semis) {
  for (scribe::NoteEdit& n : m.notes)
    if (picked(ids, n.id) && !n.locked) n.pitch = static_cast<float>(std::clamp(static_cast<double>(n.pitch) + semis, 0.0, 127.0));
}

void resetNotes(scribe::Model& m, const std::vector<std::string>& ids) {
  for (scribe::NoteEdit& n : m.notes) {
    if (!picked(ids, n.id) || n.locked) continue;
    scribe::NoteEdit d;
    d.id = n.id, d.t0 = n.t0, d.t1 = n.t1, d.orig = n.orig, d.pitch = n.orig, d.extra = n.extra;
    d.on = n.on, d.noise = n.noise, d.octave = n.octave;
    n = d;
  }
}

void setGain(scribe::Model& m, const std::string& id, float db) {
  const int i = m.index(id);
  if (i >= 0) m.notes[static_cast<size_t>(i)].gainDb = std::clamp(db, -60.f, 12.f);
}

bool setAnalyseMode(scribe::Model& m, bool chords) {
  const char* mode = chords ? "polyphonic" : "melodic";
  if (m.ana.mode == mode) return false;
  m.ana.mode = mode;
  m.ana.key.clear(), m.ana.hash.clear(), m.ana.file.clear();
  m.ana.version = 0;  // (the newest analyser of the mode, set when it is seeded)
  m.notes.clear();
  return true;
}

uint64_t mergeKey(const char* field, const std::vector<std::string>& ids) {
  uint64_t h = fnv1a64(field, std::char_traits<char>::length(field), 0x5c71be00ull);
  for (const std::string& id : ids) h = fnv1a64(id.data(), id.size(), h ^ 0x2c);
  return h | 1;  // never 0 (0 = no merging)
}

}  // namespace ops

// ---------------------------------------------------------------- MIDI ----
namespace {
// The edited pitch (MIDI) of note `n` at source sample `s`: the sung line moved with the note, its
// drift and vibrato scaled (as the canvas draws it; the synthetic vibrato and the crossfades aside).
// NaN where the frame is unvoiced.
double editedPitchAt(const scribe::Model& m, const scribe::NoteEdit& n, const MelodicAnalysis& a, double s) {
  if (a.hop <= 0 || a.f0.empty()) return std::nan("");
  const int64_t i = gl::clampSafe<int64_t>(static_cast<int64_t>(std::llround(s / a.hop)), 0, static_cast<int64_t>(a.f0.size()) - 1);
  const double F = a.f0[static_cast<size_t>(i)];
  if (F <= 0) return std::nan("");
  double C = i < static_cast<int64_t>(a.centre.size()) ? a.centre[static_cast<size_t>(i)] : F;
  if (C <= 0) C = F;
  const double P = scribe::targetCentre(m, n);
  return F + (P - n.orig) + (n.drift * m.g.steady - 1.0) * (C - n.orig) + (n.vib - 1.0) * (F - C);
}
}  // namespace

MidiFileData modelToMidi(const scribe::Model& m, const TempoMap& map, int ppq, double startTick, double sourceStart, double speed,
                         const std::string& trackName, const MelodicAnalysis* bends) {
  MidiFileData d;
  d.division = std::max(24, ppq);
  d.tempo = map.bpmAt(startTick);
  MidiTrack tr;
  tr.name = trackName;
  const double sr = m.src.sampleRate > 0 ? m.src.sampleRate : 48000.0;
  const double t0Sec = map.secondsAt(startTick);
  const double sp = speed > 1e-6 ? speed : 1.0;
  const double scale = static_cast<double>(d.division) / std::max(1, ppq);
  for (const scribe::NoteEdit& n : m.notes) {
    if (!n.on || n.noise || n.t1 <= n.t0) continue;
    const double a = (static_cast<double>(n.t0 + n.o0) / sr - sourceStart) / sp, b = (static_cast<double>(n.t1 + n.o1) / sr - sourceStart) / sp;
    if (b <= 0) continue;
    const double ta = map.tickAtSeconds(t0Sec + std::max(0.0, a)), tb = map.tickAtSeconds(t0Sec + b);
    MidiNote mn;
    mn.start = static_cast<int64_t>(std::llround(ta * scale));
    mn.length = std::max<int64_t>(1, static_cast<int64_t>(std::llround(tb * scale)) - mn.start);
    mn.pitch = std::clamp(static_cast<int>(std::lround(scribe::targetCentre(m, n))), 0, 127);
    mn.velocity = std::clamp(static_cast<int>(std::lround(100.0 * std::pow(10.0, n.gainDb / 40.0))), 1, 127);
    tr.notes.push_back(mn);
  }
  std::sort(tr.notes.begin(), tr.notes.end(), [](const MidiNote& x, const MidiNote& y) { return x.start != y.start ? x.start < y.start : x.pitch < y.pitch; });
  if (bends && !tr.notes.empty()) {
    // each note's line as (file tick, semitones from its key), sampled every 1/32 beat
    struct Pt {
      int64_t tick;
      double semis;
    };
    std::vector<Pt> pts;
    const int64_t step = std::max<int64_t>(1, d.division / 32);
    double widest = 0;
    std::vector<const scribe::NoteEdit*> order;  // the notes as written (by output start)
    for (const scribe::NoteEdit& n : m.notes)
      if (n.on && !n.noise && n.t1 > n.t0) order.push_back(&n);
    std::sort(order.begin(), order.end(), [](const scribe::NoteEdit* x, const scribe::NoteEdit* y) { return x->t0 + x->o0 < y->t0 + y->o0; });
    int64_t lastEnd = 0;
    for (const scribe::NoteEdit* np : order) {
      const scribe::NoteEdit& n = *np;
      const double a = (static_cast<double>(n.t0 + n.o0) / sr - sourceStart) / sp, b = (static_cast<double>(n.t1 + n.o1) / sr - sourceStart) / sp;
      if (b <= 0) continue;
      const int64_t ta = static_cast<int64_t>(std::llround(map.tickAtSeconds(t0Sec + std::max(0.0, a)) * scale));
      const int64_t tb = static_cast<int64_t>(std::llround(map.tickAtSeconds(t0Sec + b) * scale));
      const int key = std::clamp(static_cast<int>(std::lround(scribe::targetCentre(m, n))), 0, 127);
      const double outLen = std::max(1.0, static_cast<double>((n.t1 + n.o1) - (n.t0 + n.o0)));
      const double srcLen = static_cast<double>(n.t1 - n.t0);
      double last = 0;
      for (int64_t t = ta; t < std::max(ta + 1, tb); t += step) {
        // file tick -> song seconds -> source seconds -> the source sample inside the note
        const double songSec = map.secondsAt(static_cast<double>(t) / scale) - t0Sec;
        const double outSample = (songSec * sp + sourceStart) * sr;
        const double src = static_cast<double>(n.t0) + (outSample - static_cast<double>(n.t0 + n.o0)) * srcLen / outLen;
        const double p = editedPitchAt(m, n, *bends, gl::clampSafe(src, static_cast<double>(n.t0), static_cast<double>(n.t1)));
        if (std::isfinite(p)) last = p - key;
        widest = std::max(widest, std::fabs(last));
        pts.push_back({t, last});
      }
      lastEnd = std::max(lastEnd, tb);
    }
    const int range = std::clamp(static_cast<int>(std::ceil(widest - 1e-6)), 2, 24);
    // the bend range (RPN 0), then the bends (only where the value changes), centred after the last note
    for (const auto& [cc, v] : {std::pair<int, int>{101, 0}, {100, 0}, {6, range}, {38, 0}, {101, 127}, {100, 127}}) tr.ctls.push_back({0, cc, v, 0});
    int prev = -1;
    for (const Pt& q : pts) {
      const int v = std::clamp(8192 + static_cast<int>(std::lround(q.semis / range * 8192.0)), 0, 16383);
      if (v == prev) continue;
      tr.ctls.push_back({q.tick, kMidiPitchBend, v, 0});
      prev = v;
    }
    if (prev != 8192) tr.ctls.push_back({lastEnd, kMidiPitchBend, 8192, 0});
  }
  d.tracks.push_back(std::move(tr));
  return d;
}

bool clipNotesToMidi(const Song& s, const Clip& c, MidiFileData& out, const MelodicAnalysis* bends) {
  scribe::Model m;
  if (c.kind != ClipKind::Audio || !clipModel(c.scribe, m) || m.notes.empty()) return false;
  const Channel* ch = s.channel(c.source);
  if (!ch) return false;
  TempoMap map;
  map.build(s);
  const ClipRate r = clipRate(*ch, c);
  std::string name = c.name.empty() ? ch->name : c.name;
  out = modelToMidi(m, map, s.ppq, static_cast<double>(c.start), c.audioStart, c.syncBpm > 0 ? 1.0 : r.speed, name, bends);
  return true;
}

const char* phaseName(Phase p) {
  switch (p) {
    case Phase::None: return "none";
    case Phase::Loading: return "loading";
    case Phase::Analysing: return "analysing";
    case Phase::Waiting: return "waiting";
    case Phase::Rendering: return "rendering";
    case Phase::Ready: return "ready";
    case Phase::Failed: return "failed";
  }
  return "?";
}

// ---------------------------------------------------------------- the service ----
struct RenderCtx {
  CurveRenderer r;
  std::string preparedFor;  // source id + analysis file
  std::atomic<bool> cancel{false};
  std::atomic<uint64_t> latest{0};
  std::atomic<float> progress{0};
};

struct Owner {
  const Sample* srcPtr = nullptr;
  std::weak_ptr<const Sample> srcWeak;
  std::string srcId;
  bool hashing = false;
  std::shared_ptr<const std::vector<float>> mono;
  std::shared_ptr<AnalysisJob> job;
  bool publishing = false, loading = false;
  std::shared_ptr<const MelodicAnalysis> ana;
  std::string anaFile;  // the shared file `ana` was read from
  // K-470 K1: the shared file was missing, so the model's own analyser made it again here. When the bytes came out
  // the same the file is restored under its name; when they did not (another CPU), `ana` is provisional: this
  // computer's own reading, used until the shared file itself turns up (a collaborator's, still on its way).
  std::shared_ptr<AnalysisJob> reJob;
  bool rePublishing = false, provisional = false;
  // K-470 K1: "Update the note engine": the newest analysis of the sound, then the edits mapped onto it.
  std::shared_ptr<AnalysisJob> upJob;
  bool upPublishing = false, upReady = false;
  scribe::Model upFrom;
  scribe::EngineUpdate up;
  std::string upError;
  // K-470 K6: the chords hint's polyphonic reading of the sound, and the share it gave (-1 not yet, -2 failed)
  std::shared_ptr<AnalysisJob> hintJob;
  std::string hintFor;  // its analysis key
  double hintShare = -1;
  bool hasSeed = false;
  scribe::Model seed;
  std::shared_ptr<RenderCtx> rc;
  std::string wantKey;  // the take being rendered (or rendered last)
  std::string latestTake;
  Phase phase = Phase::None;
  float progress = 0;
  int notes = 0;
  bool edited = false, takeReady = false;
  std::string error;
};

struct Parsed {
  bool ok = false, bypass = false, neutral = true;
  std::shared_ptr<const scribe::Model> model;
  double keyRate = 0;
  std::string key;
};

struct Service::State {
  mutable std::mutex mu;
  std::string projectDir, cacheDir;
  std::map<std::string, Owner> owners;
  std::map<std::string, std::string> takes;  // take key -> file
  std::set<std::string> lookedFor;           // take keys whose file was looked for on disk
  std::map<std::string, std::shared_ptr<const MelodicAnalysis>> analyses;  // shared file -> analysis
  std::map<uint64_t, Parsed> parsed;
  std::map<const Sample*, std::pair<std::weak_ptr<const Sample>, std::string>> ids;  // sounds hashed so far
  // The id of a sound hashed before (empty when not known). Lock held.
  std::string knownId(const SamplePtr& s) {
    auto it = ids.find(s.get());
    if (it == ids.end()) return {};
    if (it->second.first.lock() != s) {
      ids.erase(it);
      return {};
    }
    return it->second.second;
  }
  void rememberId(const SamplePtr& s, const std::string& id) {
    if (ids.size() > 256)
      for (auto i = ids.begin(); i != ids.end();) i = i->second.first.expired() ? ids.erase(i) : std::next(i);
    ids[s.get()] = {s, id};
  }
  std::atomic<int> renders{0}, analysed{0};
  std::unique_ptr<AnalysisWorker> aw;
  std::string awDir;
  SerialWorker work, render;

  std::string cache() const { return cacheDir.empty() ? (fs::path(platform::cacheRoot()) / "scribe").string() : cacheDir; }
  std::string takesDir() const { return (fs::path(cache()) / "takes").string(); }
  std::string takePath(const std::string& key) const { return (fs::path(takesDir()) / (key + ".wav")).string(); }
  // Where a shared analysis file lives (the project's Audio folder, else this computer's cache).
  std::string sharedPath(const std::string& rel, bool forWrite) const {
    if (!safeSharedName(rel)) return {};
    const std::string name = rel.substr(6);
    const std::string inProject = projectDir.empty() ? std::string() : (fs::path(projectDir) / "Audio" / name).string();
    const std::string inCache = (fs::path(cache()) / "shared" / name).string();
    if (forWrite) return inProject.empty() ? inCache : inProject;
    if (fileExists(inProject)) return inProject;
    if (fileExists(inCache)) {
      if (!inProject.empty()) {  // a project saved since: the file joins its Audio folder (and its collaborators)
        std::error_code ec;
        fs::create_directories(fs::path(inProject).parent_path(), ec);
        fs::copy_file(inCache, inProject, fs::copy_options::skip_existing, ec);
        if (!ec && fileExists(inProject)) return inProject;
      }
      return inCache;
    }
    return {};
  }
  AnalysisWorker& analyser() {
    const std::string d = (fs::path(cache()) / "analysis").string();
    if (!aw || awDir != d) {
      std::error_code ec;
      fs::create_directories(d, ec);
      aw = std::make_unique<AnalysisWorker>(d, 4);
      awDir = d;
    }
    return *aw;
  }
  // Reads a shared analysis file (worker threads; no lock held).
  static std::shared_ptr<const MelodicAnalysis> readShared(const std::string& path, std::string* err) {
    std::vector<uint8_t> b;
    if (!readBytes(path, b)) {
      if (err) *err = "cannot read the analysis file";
      return nullptr;
    }
    auto a = std::make_shared<MelodicAnalysis>();
    if (!decodeAnalysis(b.data(), b.size(), *a, nullptr, err)) return nullptr;
    return a;
  }
  // Renders `m` of `src` with `ana` into its take file and registers it (worker threads, or the
  // calling thread of an offline render). False when cancelled or failed.
  bool renderTake(RenderCtx& rc, const SamplePtr& src, const std::string& srcId, const std::string& anaFile,
                  const std::shared_ptr<const MelodicAnalysis>& ana, const scribe::Model& m, const std::string& key, uint64_t gen,
                  const std::string& owner) {
    if (gen && rc.latest.load() != gen) return false;  // a newer model is on its way
    // K-470 K1: the model's own renderer (an old Scribe: the frozen one it was made with)
    RenderOptions ro;
    ro.version = scribe::rendererFor(m);
    const std::string prep = srcId + "|" + anaFile + "|" + std::to_string(ro.version) + "|" + std::to_string(reinterpret_cast<uintptr_t>(ana.get()));
    if (rc.preparedFor != prep) {
      if (!rc.r.prepare(channelsOf(*src), src->sampleRate, ana, ro)) return false;
      rc.preparedFor = prep;
    }
    rc.r.setModel(m);
    rc.progress.store(0);
    if (!rc.r.render(0, [&rc](float f) { rc.progress.store(f, std::memory_order_relaxed); }, gen ? &rc.cancel : nullptr)) return false;
    const std::string path = takePath(key);
    if (!writeTake(path, rc.r.take(), src->sampleRate)) return false;
    // K-321 c: the take is its source second for second (pitch only): an exact map.
    if (!src->path.empty()) prov::write(path, prov::linear(src->path, 0.0, src->seconds(), src->seconds(), false, "scribe", nullptr, src->seconds()));
    {
      std::lock_guard<std::mutex> lk(mu);
      takes[key] = path;
      auto it = owners.find(owner);
      if (it != owners.end() && it->second.srcPtr == src.get()) it->second.latestTake = path;
    }
    renders.fetch_add(1);
    sampleCache().forget(path);  // (a file that failed to load once at this name is read again)
    sampleCache().bumpGeneration();  // the app builds its program again: the take swaps in
    return true;
  }
  // The owner's analysis (the shared file the model names) is held: true. False while it loads or is
  // missing (phase Loading / Waiting / Failed set). Lock held.
  bool ensureAnalysis(Owner& o, const std::string& owner, const SamplePtr& source, const scribe::Model& model) {
    if (!o.ana || o.anaFile != model.ana.file || o.provisional) {
      auto it = analyses.find(model.ana.file);
      if (it != analyses.end()) {
        o.ana = it->second;
        o.anaFile = model.ana.file;
        o.provisional = false;
      }
    }
    std::string path;
    if (o.ana && o.anaFile == model.ana.file) {
      if (!o.provisional) return true;
      path = sharedPath(model.ana.file, false);  // the shared file itself has turned up: it replaces this computer's reading
      if (path.empty() || o.loading) return true;
    }
    if (o.loading) {
      o.phase = Phase::Loading;
      return false;
    }
    if (path.empty()) path = sharedPath(model.ana.file, false);
    if (path.empty()) return remake(o, owner, source, model);
    o.loading = true;
    o.phase = Phase::Loading;
    SamplePtr src = source;
    const std::string file = model.ana.file;
    State* S = this;
    work.post([S, owner, src, path, file] {
      std::string err;
      std::shared_ptr<const MelodicAnalysis> a = State::readShared(path, &err);
      std::lock_guard<std::mutex> lk2(S->mu);
      auto it = S->owners.find(owner);
      if (it == S->owners.end() || it->second.srcPtr != src.get()) return;
      it->second.loading = false;
      if (!a) {
        if (it->second.provisional) return;  // (this computer's own reading stays)
        it->second.phase = Phase::Failed;
        it->second.error = err.empty() ? "the analysis file is damaged" : err;
        return;
      }
      S->analyses[file] = a;
      it->second.ana = a;
      it->second.anaFile = file;
      it->second.provisional = false;
    });
    return false;
  }
  // K-470 K1: a seeded model whose shared analysis file is missing (a project copied without its Audio folder; a
  // collaborator's file not here yet): the model's own analyser (never the newest) reads the sound again, so its
  // note ids and edits still match. Bytes that come out the same restore the file under its name; otherwise the
  // reading is provisional until the file itself turns up. Lock held; false until the analysis is held.
  bool remake(Owner& o, const std::string& owner, const SamplePtr& source, const scribe::Model& model) {
    if (model.notes.empty()) {  // (not seeded: only the shared file may seed it)
      o.phase = Phase::Waiting;
      return false;
    }
    const uint32_t v = analyserToRun(model.ana.version, settingsOf(model.ana).mode);
    if (v == 0) {
      o.phase = Phase::Failed;
      o.error = "these notes were made by a newer Scribe and their analysis file is missing: the original plays";
      return false;
    }
    if (!o.reJob) {
      if (!o.mono) o.mono = monoOf(*source);
      o.reJob = analyser().request(o.srcId, o.mono, source->sampleRate, settingsOf(model.ana), v);
    }
    o.phase = Phase::Analysing;
    o.progress = o.reJob->progress();
    const AnalysisJob::State js = o.reJob->state();
    if (js == AnalysisJob::Failed || js == AnalysisJob::Cancelled) {
      o.phase = Phase::Failed;
      o.error = "the analysis file is missing and could not be made again";
      o.reJob.reset();
      return false;
    }
    if (js != AnalysisJob::Done || o.rePublishing) return false;
    o.rePublishing = true;
    std::shared_ptr<const MelodicAnalysis> res = o.reJob->result();
    const std::string file = model.ana.file, srcId = o.srcId, path = sharedPath(file, true);
    State* S = this;
    SamplePtr src = source;
    work.post([S, owner, src, res, file, srcId, path] {
      bool exact = false;
      if (res) {
        const std::vector<uint8_t> bytes = encodeAnalysis(*res, srcId);
        exact = file == "Audio/" + sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
        if (exact && !fileExists(path)) writeBytesAtomic(path, bytes);  // the project has its file again
      }
      std::lock_guard<std::mutex> lk2(S->mu);
      auto it = S->owners.find(owner);
      if (it == S->owners.end() || it->second.srcPtr != src.get()) return;
      Owner& w = it->second;
      w.rePublishing = false;
      w.reJob.reset();
      if (!res) {
        w.phase = Phase::Failed;
        w.error = "the analysis file is missing and could not be made again";
        return;
      }
      if (exact) S->analyses[file] = res;
      w.ana = res;
      w.anaFile = file;
      w.provisional = !exact;
    });
    return false;
  }
  const Parsed& parse(const std::string& text, bool link) {
    const uint64_t h = fnvText(text) ^ (link ? 0x11ull : 0x22ull);
    auto it = parsed.find(h);
    if (it != parsed.end()) return it->second;
    if (parsed.size() > 512) parsed.clear();
    Parsed p;
    auto m = std::make_shared<scribe::Model>();
    if (link) {
      ClipLink l;
      if (parseClipLink(text, l) && scribe::fromJson(l.model, *m)) p.ok = true, p.bypass = l.bypass;
    } else {
      Json j;
      if (jsonParse(text, j) && scribe::fromJson(j, *m)) p.ok = true;
    }
    p.neutral = !p.ok || modelNeutral(*m);
    p.model = std::move(m);
    return parsed[h] = std::move(p);
  }
};

Service& Service::get() {
  static Service* s = new Service();  // never destroyed (workers may still be finishing at exit)
  return *s;
}

Service::Service() : st_(std::make_shared<State>()) {}

void Service::setFolders(const std::string& projectDir, const std::string& cacheDir) {
  std::lock_guard<std::mutex> lk(st_->mu);
  st_->projectDir = projectDir;
  st_->cacheDir = cacheDir;
}

std::string Service::takesDir() const {
  std::lock_guard<std::mutex> lk(st_->mu);
  return st_->takesDir();
}

bool Service::update(const std::string& owner, const SamplePtr& source, const scribe::Model& model, scribe::Model* writeBack) {
  State* S = st_.get();
  std::lock_guard<std::mutex> lk(S->mu);
  Owner& o = S->owners[owner];
  if (!source || source->frames() < 2 || source->sampleRate <= 0) {
    o.phase = Phase::Loading;
    return false;
  }
  if (o.srcPtr != source.get()) {  // a new sound: start over (its takes stay cached by key)
    Owner fresh;
    fresh.srcPtr = source.get();
    fresh.srcWeak = source;
    fresh.srcId = S->knownId(source);
    o = std::move(fresh);
  }
  o.error.clear();
  // 1. the sound's id (and its mono mix for the analysis), on the worker
  if (o.srcId.empty()) {
    if (!o.hashing) {
      o.hashing = true;
      SamplePtr src = source;
      const bool needMono = model.notes.empty() && model.ana.file.empty();
      S->work.post([S, owner, src, needMono] {
        std::string id = soundId(*src);
        std::shared_ptr<const std::vector<float>> mono = needMono ? monoOf(*src) : nullptr;
        std::lock_guard<std::mutex> lk2(S->mu);
        auto it = S->owners.find(owner);
        if (it == S->owners.end() || it->second.srcPtr != src.get()) return;
        S->rememberId(src, id);
        it->second.srcId = id;
        it->second.mono = std::move(mono);
        it->second.hashing = false;
      });
    }
    o.phase = Phase::Loading;
    return false;
  }
  if (!model.src.id.empty() && model.src.id != o.srcId) {
    o.phase = Phase::Failed;
    o.error = "the audio changed since its notes were found: the original plays";
    return false;
  }
  const scribe::SourceRef srcRef{o.srcId, source->sampleRate, static_cast<int64_t>(source->frames()), source->mono() ? 1 : 2};
  // 2. not seeded yet
  if (model.notes.empty()) {
    if (o.hasSeed) {
      *writeBack = o.seed;
      writeBack->extra = model.extra;  // (unknown keys kept)
      o.hasSeed = false;
      o.phase = Phase::Ready;
      return true;
    }
    if (!model.ana.file.empty()) {  // analysed somewhere already: only that shared file seeds it
      if (o.loading) {
        o.phase = Phase::Loading;
        return false;
      }
      const std::string path = S->sharedPath(model.ana.file, false);
      if (path.empty()) {
        o.phase = Phase::Waiting;  // a collaborator's file still on its way
        return false;
      }
      o.loading = true;
      o.phase = Phase::Loading;
      SamplePtr src = source;
      const scribe::AnalysisRef ana = model.ana;
      const std::string file = model.ana.file;
      S->work.post([S, owner, src, path, ana, srcRef, file] {
        std::string err;
        std::shared_ptr<const MelodicAnalysis> a = State::readShared(path, &err);
        std::lock_guard<std::mutex> lk2(S->mu);
        auto it = S->owners.find(owner);
        if (it == S->owners.end() || it->second.srcPtr != src.get()) return;
        Owner& w = it->second;
        w.loading = false;
        if (!a) {
          w.phase = Phase::Failed;
          w.error = err.empty() ? "the analysis file is damaged" : err;
          return;
        }
        S->analyses[file] = a;
        w.ana = a;
        w.anaFile = file;
        w.seed = scribe::seedFromAnalysis(*a, srcRef, ana);
        w.hasSeed = true;
      });
      return false;
    }
    // analysed here: the AnalysisWorker, then the shared file, then the seed from that file
    if (!o.job) {
      if (!o.mono) o.mono = monoOf(*source);
      o.job = S->analyser().request(o.srcId, o.mono, source->sampleRate, settingsOf(model.ana));
    }
    o.progress = o.job->progress();
    o.phase = Phase::Analysing;
    const AnalysisJob::State js = o.job->state();
    if (js == AnalysisJob::Failed || js == AnalysisJob::Cancelled) {
      o.phase = Phase::Failed;
      o.error = "the analysis found no pitched sound";
      o.job.reset();
      return false;
    }
    if (js == AnalysisJob::Done && !o.publishing) {
      o.publishing = true;
      SamplePtr src = source;
      std::shared_ptr<const MelodicAnalysis> res = o.job->result();
      scribe::AnalysisRef ana = model.ana;
      ana.key = o.job->key();
      // K-470 K1: a new Scribe is made with the newest engines and keeps them (K6: the newest of its mode; a melodic
      // analysis made here is always the newest melodic one)
      ana.version = res ? res->analyserVersion : kMelodicAnalyserVersion;
      ana.renderer = kRendererVersion;
      const std::string srcId = o.srcId;
      S->work.post([S, owner, src, res, ana, srcRef, srcId]() mutable {
        std::string err;
        std::shared_ptr<const MelodicAnalysis> a;
        std::string file;
        if (res) {
          const std::vector<uint8_t> bytes = encodeAnalysis(*res, srcId);
          file = "Audio/" + sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
          ana.hash = hex16(fnv1a64(bytes.data(), bytes.size()));
          ana.file = file;
          std::string path;
          {
            std::lock_guard<std::mutex> lk2(S->mu);
            path = S->sharedPath(file, true);
          }
          if (!fileExists(path) && !writeBytesAtomic(path, bytes)) err = "cannot write the analysis file";
          else a = State::readShared(path, &err);  // the seed comes from the shared file, as everyone else's does
        }
        std::lock_guard<std::mutex> lk2(S->mu);
        auto it = S->owners.find(owner);
        if (it == S->owners.end() || it->second.srcPtr != src.get()) return;
        Owner& w = it->second;
        w.publishing = false;
        w.job.reset();
        w.mono.reset();
        if (!a) {
          w.phase = Phase::Failed;
          w.error = err.empty() ? "the analysis failed" : err;
          return;
        }
        S->analysed.fetch_add(1);
        S->analyses[file] = a;
        w.ana = a;
        w.anaFile = file;
        w.seed = scribe::seedFromAnalysis(*a, srcRef, ana);
        w.hasSeed = true;
      });
    }
    return false;
  }
  // 3. seeded
  o.notes = static_cast<int>(model.notes.size());
  if (model.src.id.empty()) {  // (a model seeded elsewhere without its source: filled once)
    *writeBack = model;
    writeBack->src = srcRef;
    return true;
  }
  o.edited = !modelNeutral(model);
  if (!o.edited) {
    if (!model.ana.file.empty()) S->ensureAnalysis(o, owner, source, model);  // K-84 phase 6: the editor draws its curves
    o.phase = Phase::Ready;
    o.takeReady = false;
    o.progress = 1;
    return false;
  }
  // K-470 K1: a take of a provisional analysis (made again here, not the shared file's bytes) has a key of its own
  const std::string key = takeKey(model, source->sampleRate) + (o.provisional && o.anaFile == model.ana.file ? "p" : "");
  if (S->takes.count(key)) {
    o.phase = Phase::Ready;
    o.takeReady = true;
    o.latestTake = S->takes[key];
    o.progress = 1;
    return false;
  }
  if (!S->lookedFor.count(key)) {  // rendered in an earlier session: the cache has it
    S->lookedFor.insert(key);
    const std::string p = S->takePath(key);
    if (fileExists(p)) {
      S->takes[key] = p;
      o.latestTake = p;
      o.phase = Phase::Ready;
      o.takeReady = true;
      sampleCache().bumpGeneration();
      return false;
    }
  }
  o.takeReady = false;
  // the analysis the renderer reads (the shared file named by the model)
  if (!S->ensureAnalysis(o, owner, source, model)) return false;
  // 4. render (the newest model wins)
  if (!o.rc) o.rc = std::make_shared<RenderCtx>();
  o.phase = Phase::Rendering;
  o.progress = o.rc->progress.load();
  if (o.wantKey == key) return false;  // on its way
  o.wantKey = key;
  const uint64_t gen = o.rc->latest.fetch_add(1) + 1;
  o.rc->cancel.store(true);  // stops an older render at its next segment
  std::shared_ptr<RenderCtx> rc = o.rc;
  SamplePtr src = source;
  std::shared_ptr<const MelodicAnalysis> ana = o.ana;
  const std::string srcId = o.srcId, file = o.anaFile;
  scribe::Model m = model;
  S->render.post([S, rc, src, srcId, file, ana, m, key, gen, owner] {
    if (rc->latest.load() != gen) return;
    rc->cancel.store(false);
    S->renderTake(*rc, src, srcId, file, ana, m, key, gen, owner);
  });
  return false;
}

bool Service::startEngineUpdate(const std::string& owner, const SamplePtr& source, const scribe::Model& model) {
  State* S = st_.get();
  std::lock_guard<std::mutex> lk(S->mu);
  auto it = S->owners.find(owner);
  if (!source || model.notes.empty() || it == S->owners.end()) return false;
  Owner& o = it->second;
  if (o.srcPtr != source.get() || o.srcId.empty() || (!model.src.id.empty() && model.src.id != o.srcId)) return false;
  if (o.upJob) o.upJob->cancel();
  o.upFrom = model;
  o.up = {};
  o.upReady = o.upPublishing = false;
  o.upError.clear();
  o.upJob = S->analyser().request(o.srcId, monoOf(*source), source->sampleRate, settingsOf(model.ana), kMelodicAnalyserVersion);
  return true;
}

bool Service::engineUpdatePending(const std::string& owner) const {
  State* S = st_.get();
  std::lock_guard<std::mutex> lk(S->mu);
  auto it = S->owners.find(owner);
  if (it == S->owners.end()) return false;
  const Owner& o = it->second;
  return o.upJob || o.upPublishing || o.upReady || !o.upError.empty();
}

Service::ChordHint Service::chordHint(const std::string& owner, const SamplePtr& source, const scribe::Model& model) {
  ChordHint h;
  State* S = st_.get();
  std::lock_guard<std::mutex> lk(S->mu);
  auto it = S->owners.find(owner);
  if (!source || model.notes.empty() || model.ana.mode != "melodic" || it == S->owners.end()) return h;
  Owner& o = it->second;
  if (o.srcPtr != source.get() || o.srcId.empty() || (!model.src.id.empty() && model.src.id != o.srcId)) return h;
  MelodicSettings s = settingsOf(model.ana);
  s.mode = 1;
  const std::string key = analysisKey(o.srcId, s);
  if (o.hintFor != key) {  // (a new sound or other settings: read again)
    if (o.hintJob) o.hintJob->cancel();
    o.hintJob.reset();
    o.hintFor = key;
    o.hintShare = -1;
  }
  if (o.hintShare == -1 && !o.hintJob) o.hintJob = S->analyser().request(o.srcId, monoOf(*source), source->sampleRate, s);
  if (o.hintJob && o.hintJob->finished()) {
    const std::shared_ptr<const MelodicAnalysis> r = o.hintJob->result();
    o.hintShare = r ? chordShare(*r) : -2;
    o.hintJob.reset();
  }
  if (o.hintShare == -2) return h;
  h.applies = true;
  h.ready = o.hintShare >= 0;
  h.share = std::max(0.0, o.hintShare);
  h.show = h.ready && h.share > kChordHintShare;
  return h;
}

int Service::pollEngineUpdate(const std::string& owner, scribe::EngineUpdate* out, std::string* err) {
  State* S = st_.get();
  std::lock_guard<std::mutex> lk(S->mu);
  auto it = S->owners.find(owner);
  if (it == S->owners.end()) {
    if (err) *err = "no sound";
    return -1;
  }
  Owner& o = it->second;
  if (o.upReady) {
    if (out) *out = std::move(o.up);
    o.up = {};
    o.upReady = false;
    return 1;
  }
  if (!o.upError.empty()) {
    if (err) *err = o.upError;
    o.upError.clear();
    return -1;
  }
  if (!o.upJob) {
    if (err) *err = "no update was started";
    return -1;
  }
  const AnalysisJob::State js = o.upJob->state();
  if (js == AnalysisJob::Failed || js == AnalysisJob::Cancelled) {
    o.upJob.reset();
    if (err) *err = "the newer analysis failed";
    return -1;
  }
  if (js != AnalysisJob::Done || o.upPublishing) return 0;
  o.upPublishing = true;
  std::shared_ptr<const MelodicAnalysis> res = o.upJob->result();
  scribe::AnalysisRef ref = o.upFrom.ana;
  ref.key = o.upJob->key();
  ref.version = kMelodicAnalyserVersion;
  ref.renderer = kRendererVersion;
  const std::string srcId = o.srcId;
  const Sample* src = o.srcPtr;
  scribe::Model from = o.upFrom;
  S->work.post([S, owner, src, res, ref, srcId, from]() mutable {
    std::string e;
    std::shared_ptr<const MelodicAnalysis> a;
    if (res) {  // published as a shared file, as a first analysis is, and read back from it
      const std::vector<uint8_t> bytes = encodeAnalysis(*res, srcId);
      ref.file = "Audio/" + sha256Hex(bytes.data(), bytes.size()) + ".glpitch";
      ref.hash = hex16(fnv1a64(bytes.data(), bytes.size()));
      std::string path;
      {
        std::lock_guard<std::mutex> lk2(S->mu);
        path = S->sharedPath(ref.file, true);
      }
      if (!fileExists(path) && !writeBytesAtomic(path, bytes)) e = "cannot write the analysis file";
      else a = State::readShared(path, &e);
    }
    scribe::EngineUpdate up;
    if (a) up = scribe::mapEdits(from, *a, ref);
    std::lock_guard<std::mutex> lk2(S->mu);
    auto w = S->owners.find(owner);
    if (w == S->owners.end() || w->second.srcPtr != src) return;
    Owner& ow = w->second;
    ow.upPublishing = false;
    ow.upJob.reset();
    if (!a) {
      ow.upError = e.empty() ? "the newer analysis failed" : e;
      return;
    }
    S->analyses[ref.file] = a;
    ow.up = std::move(up);
    ow.upReady = true;
  });
  return 0;
}

Status Service::status(const std::string& owner) const {
  std::lock_guard<std::mutex> lk(st_->mu);
  Status s;
  auto it = st_->owners.find(owner);
  if (it == st_->owners.end()) return s;
  const Owner& o = it->second;
  s.phase = o.phase;
  s.progress = o.phase == Phase::Rendering && o.rc ? o.rc->progress.load() : o.phase == Phase::Analysing && o.job ? o.job->progress() : o.progress;
  s.notes = o.notes;
  s.edited = o.edited;
  s.takeReady = o.takeReady;
  s.error = o.error;
  return s;
}

std::shared_ptr<const MelodicAnalysis> Service::analysis(const std::string& owner) const {
  std::lock_guard<std::mutex> lk(st_->mu);
  auto it = st_->owners.find(owner);
  return it == st_->owners.end() ? nullptr : it->second.ana;
}

void Service::forget(const std::string& owner) {
  std::lock_guard<std::mutex> lk(st_->mu);
  auto it = st_->owners.find(owner);
  if (it == st_->owners.end()) return;
  if (it->second.rc) it->second.rc->cancel.store(true), it->second.rc->latest.fetch_add(1);
  if (it->second.job) it->second.job->cancel();
  if (it->second.reJob) it->second.reJob->cancel();
  if (it->second.upJob) it->second.upJob->cancel();
  st_->owners.erase(it);
}

SamplePtr Service::take(const std::string& owner, const scribe::Model& model, const SamplePtr& source, bool wait) {
  if (!source || modelNeutral(model)) return nullptr;
  State* S = st_.get();
  const std::string key = takeKey(model, source->sampleRate);
  std::string path, latest;
  std::shared_ptr<const MelodicAnalysis> ana;
  {
    std::lock_guard<std::mutex> lk(S->mu);
    const std::string id = S->knownId(source);
    if (!id.empty() && !model.src.id.empty() && id != model.src.id) return nullptr;  // edits of another sound
    auto t = S->takes.find(key);
    if (t != S->takes.end()) path = t->second;
    auto o = S->owners.find(owner);
    if (o != S->owners.end() && o->second.srcPtr == source.get()) {
      latest = o->second.latestTake;
    } else if (o == S->owners.end()) {
      // 0.8.0: a program build of a Scribe instrument asks by its file (pluginOwner(path)); the instruments on
      // that file have owners of their own (pluginOwner(path, channel)). The one rendering this very model is
      // the one asking: its last take plays meanwhile (never another instrument's take of the same file).
      const std::string pre = owner + "#";
      for (auto it = S->owners.lower_bound(pre); it != S->owners.end() && it->first.compare(0, pre.size(), pre) == 0; ++it)
        if (it->second.srcPtr == source.get() && it->second.wantKey == key) {
          latest = it->second.latestTake;
          break;
        }
    }
    auto a = S->analyses.find(model.ana.file);
    if (a != S->analyses.end()) ana = a->second;
    if (path.empty() && wait && fileExists(S->takePath(key))) path = S->takes[key] = S->takePath(key);
  }
  if (!path.empty()) {
    SamplePtr t = fitting(wait ? sampleCache().get(path) : sampleCache().request(path), source);
    if (t || !wait) {
      if (t) return t;
      if (!latest.empty() && latest != path) return fitting(sampleCache().request(latest), source);
      return nullptr;
    }
  }
  if (!wait) return latest.empty() ? nullptr : fitting(sampleCache().request(latest), source);
  // An offline render: the take now, on this thread (of this sound only).
  {
    std::string id;
    {
      std::lock_guard<std::mutex> lk(S->mu);
      id = S->knownId(source);
    }
    if (id.empty()) {
      id = soundId(*source);
      std::lock_guard<std::mutex> lk(S->mu);
      S->rememberId(source, id);
    }
    if (!model.src.id.empty() && id != model.src.id) return nullptr;
  }
  bool provisional = false;
  if (!ana) {
    std::string p;
    {
      std::lock_guard<std::mutex> lk(S->mu);
      p = S->sharedPath(model.ana.file, false);
    }
    if (!p.empty()) ana = State::readShared(p, nullptr);
    if (ana) {
      std::lock_guard<std::mutex> lk(S->mu);
      S->analyses[model.ana.file] = ana;
    } else {
      // K-470 K1: the file is missing or damaged: the model's own analyser reads the sound again, here (see remake)
      const MelodicSettings ms = settingsOf(model.ana);
      const uint32_t v = analyserToRun(model.ana.version, ms.mode);
      if (v == 0 || model.notes.empty()) return nullptr;
      auto a = std::make_shared<MelodicAnalysis>();
      const std::shared_ptr<const std::vector<float>> mono = monoOf(*source);
      if (!analyseVersion(v, mono->data(), static_cast<int64_t>(mono->size()), source->sampleRate, ms, *a)) return nullptr;
      const std::vector<uint8_t> bytes = encodeAnalysis(*a, model.src.id);
      if (model.ana.file == "Audio/" + sha256Hex(bytes.data(), bytes.size()) + ".glpitch") {  // the same bytes: the file is back
        std::string w;
        {
          std::lock_guard<std::mutex> lk(S->mu);
          w = S->sharedPath(model.ana.file, true);
        }
        if (!w.empty() && !fileExists(w)) writeBytesAtomic(w, bytes);
        std::lock_guard<std::mutex> lk(S->mu);
        S->analyses[model.ana.file] = a;
      } else {
        provisional = true;
      }
      ana = a;
    }
  }
  // (a take of a provisional analysis is kept apart: the shared file, once here, renders the real one)
  const std::string renderKey = provisional ? key + "p" : key;
  RenderCtx rc;
  if (!S->renderTake(rc, source, model.src.id, model.ana.file, ana, model, renderKey, 0, owner)) return nullptr;
  std::string done;
  {
    std::lock_guard<std::mutex> lk(S->mu);
    done = S->takes[renderKey];
  }
  return fitting(sampleCache().get(done), source);
}

namespace {
thread_local const SongKeysScope* gSongKeys = nullptr;
}  // namespace
struct SongKeysAccess {
  // The model with the song's key at songTick when it takes its key from the song (else the model itself).
  static const scribe::Model& resolve(const scribe::Model& m, double songTick, bool beats, scribe::Model& tmp) {
    const SongKeysScope* s = gSongKeys;
    if (!m.g.fromSong || songTick < 0 || !s) return m;
    tmp = m;
    scribe::applySongKey(tmp, s->spans_.data(), static_cast<int>(s->spans_.size()), beats ? songTick * s->ppq_ : songTick);
    return tmp;
  }
};
SongKeysScope::SongKeysScope(std::vector<HarmonySpan> spans, int ppq) : spans_(std::move(spans)), ppq_(ppq > 0 ? ppq : 96), prev_(gSongKeys) {
  gSongKeys = this;
}
SongKeysScope::~SongKeysScope() { gSongKeys = prev_; }

SamplePtr Service::takeForLink(const std::string& owner, const std::string& linkText, const SamplePtr& source, bool wait, double songTick) {
  std::shared_ptr<const scribe::Model> m;
  {
    std::lock_guard<std::mutex> lk(st_->mu);
    const Parsed& p = st_->parse(linkText, true);
    if (!p.ok || p.bypass || p.neutral) return nullptr;
    m = p.model;
  }
  scribe::Model tmp;
  return take(owner, SongKeysAccess::resolve(*m, songTick, false, tmp), source, wait);
}

SamplePtr Service::takeForModelText(const std::string& owner, const std::string& modelText, const SamplePtr& source, bool wait, double songBeat) {
  std::shared_ptr<const scribe::Model> m;
  {
    std::lock_guard<std::mutex> lk(st_->mu);
    const Parsed& p = st_->parse(modelText, false);
    if (!p.ok || p.neutral) return nullptr;
    m = p.model;
  }
  scribe::Model tmp;
  return take(owner, SongKeysAccess::resolve(*m, songBeat, true, tmp), source, wait);
}

bool Service::waitIdle(int ms) {
  using C = std::chrono::steady_clock;
  const auto end = C::now() + std::chrono::milliseconds(ms);
  for (;;) {
    const int left = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(end - C::now()).count());
    if (left <= 0) return false;
    bool ok = st_->work.drain(left) && st_->render.drain(left);
    {
      std::lock_guard<std::mutex> lk(st_->mu);
      if (st_->aw) ok = ok && st_->aw->waitIdle(std::max(1, left));
    }
    if (ok && st_->work.pending() == 0 && st_->render.pending() == 0) return true;
  }
}

int Service::rendersDone() const { return st_->renders.load(); }
int Service::analysesDone() const { return st_->analysed.load(); }

void Service::reset() {
  waitIdle(30000);
  std::lock_guard<std::mutex> lk(st_->mu);
  st_->owners.clear();
  st_->takes.clear();
  st_->lookedFor.clear();
  st_->analyses.clear();
  st_->parsed.clear();
}

SamplePtr clipTake(const Clip& c, const SamplePtr& raw, bool wait) {
  if (c.scribe.empty() || !raw) return nullptr;
  return Service::get().takeForLink(clipOwner(c.id), c.scribe, raw, wait, static_cast<double>(c.start));  // K-477 H5: its key where it starts
}

}  // namespace gl::pitch::link
