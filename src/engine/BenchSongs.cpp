// Gridline - K-471 / K-474 (0.8.0): the benchmark projects (BenchSongs.h).
#include "BenchSongs.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include "../core/AudioBuffer.h"
#include "../core/Params.h"
#include "../core/PluginInfo.h"
#include "../core/Project.h"
#include "../core/WavWriter.h"
#include "../packs/plasma/plasma.h"

namespace gl::benchsongs {

namespace {

// xorshift32: the same numbers everywhere (std distributions differ between standard libraries).
struct Rng {
  uint32_t s;
  explicit Rng(uint32_t seed) : s(seed ? seed * 2654435761u : 0x9E3779B9u) {}
  uint32_t next() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
  }
  int range(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<uint32_t>(hi - lo + 1)); }  // [lo, hi]
  float unit() { return static_cast<float>(next() >> 8) / 16777216.0f; }
};

const char* const kInstruments[] = {"gl.synth", "gl.keys", "gl.pads", "gl.kick", "gl.snare", "gl.hat", "gl.clap", "gl.synth"};
const char* const kEffects[] = {"gl.eq", "gl.comp", "gl.delay", "gl.chorus", "gl.reverb", "gl.limiter"};
const char* const kHeavyEffects[] = {"gl.reverb", "gl.chorus", "gl.delay", "gl.comp", "gl.reverb", "gl.eq"};

Song base(double tempo) {
  Song s = makeEmptySong();
  s.tempo = tempo;
  return s;
}

Channel& addChannel(Song& s, const std::string& name, const std::string& type, ObjectId track) {
  Channel c;
  c.id = s.allocateId();
  c.name = name;
  c.plugin = defaultPluginState(type);
  c.mixerTrack = track == kNoId ? s.masterId() : track;
  s.channels.push_back(std::move(c));
  return s.channels.back();
}

// A mixer track sending to `to` (the master when kNoId).
MixerTrack& addTrack(Song& s, const std::string& name, ObjectId to = kNoId) {
  MixerTrack t;
  t.id = s.allocateId();
  t.name = name;
  t.sends.push_back({to == kNoId ? s.masterId() : to, 1.0f, false});
  s.mixer.push_back(std::move(t));
  return s.mixer.back();
}

void setSlot(MixerTrack& t, int k, const std::string& type) {
  EffectSlot& e = t.slots[static_cast<size_t>(k)];
  e = EffectSlot{};
  e.plugin = defaultPluginState(type);
}

void setParam(PluginState& p, int k, float v) {
  if (k >= 0 && static_cast<size_t>(k) < p.params.size()) p.params[static_cast<size_t>(k)] = v;
}

Pattern& addPattern(Song& s, const std::string& name, int bars) {
  Pattern p;
  p.id = s.allocateId();
  p.name = name;
  p.bars = bars;
  s.patterns.push_back(std::move(p));
  return s.patterns.back();
}

// Notes that keep an instrument busy: one per beat (three quarters of a beat long), a chord of
// `voices` notes, pitches walking over two octaves.
std::vector<Note> busyNotes(const Song& s, int bars, int voices, int root, Rng& rng) {
  std::vector<Note> ns;
  const Tick beat = s.beatTicks();
  const int beats = bars * s.timeSigNum;
  for (int b = 0; b < beats; ++b)
    for (int v = 0; v < voices; ++v) {
      Note n;
      n.start = static_cast<Tick>(b) * beat;
      n.length = beat * 3 / 4;
      n.pitch = std::clamp(root + (b * 5 + v * 4) % 24, 0, 127);
      n.velocity = 70 + rng.range(0, 40);
      ns.push_back(n);
    }
  return ns;
}

// ---------------------------------------------------------------- engine sets

void makeLight(Song& s, Rng& rng) {
  Pattern& p = s.patterns[0];
  p.bars = 4;
  for (int i = 0; i < 8; ++i) {
    MixerTrack& t = addTrack(s, "Light " + std::to_string(i + 1));
    setSlot(t, 0, "gl.eq");
    setSlot(t, 1, "gl.comp");
    const ObjectId tid = t.id;
    Channel& c = addChannel(s, "Synth " + std::to_string(i + 1), "gl.synth", tid);
    s.patterns[0].notes[c.id] = busyNotes(s, 4, 2, 48 + i * 2, rng);
  }
}

void makeWide(Song& s, Rng& rng) {
  s.patterns[0].bars = 4;
  for (int i = 0; i < 64; ++i) {
    MixerTrack& t = addTrack(s, "Wide " + std::to_string(i + 1));
    setSlot(t, 0, "gl.eq");
    const ObjectId tid = t.id;
    Channel& c = addChannel(s, "Plasma " + std::to_string(i + 1), "gl.plasma", tid);
    setParam(c.plugin, packs::plasma::oscP(0, packs::plasma::O_Unison), 8);
    c.gain = 0.2f;
    s.patterns[0].notes[c.id] = busyNotes(s, 4, 2, 40 + i % 24, rng);
  }
}

void makeDeep(Song& s, Rng& rng) {
  s.patterns[0].bars = 4;
  // Built from the end of the chain: C (4 effects) -> master, B (10) -> C, A (10) -> B.
  ObjectId c = addTrack(s, "Chain C").id;
  ObjectId b = addTrack(s, "Chain B", c).id;
  ObjectId a = addTrack(s, "Chain A", b).id;
  int k = 0;
  for (ObjectId id : {a, b, c}) {
    MixerTrack* t = s.mixerTrack(id);
    const int slots = id == c ? 4 : 10;
    for (int j = 0; j < slots; ++j) setSlot(*t, j, kHeavyEffects[static_cast<size_t>(k++) % 6]);
  }
  for (int i = 0; i < 4; ++i) {
    Channel& ch = addChannel(s, "Deep " + std::to_string(i + 1), "gl.synth", a);
    s.patterns[0].notes[ch.id] = busyNotes(s, 4, 2, 45 + i * 3, rng);
  }
}

void makeBus(Song& s, Rng& rng) {
  s.patterns[0].bars = 4;
  const ObjectId ret = addTrack(s, "Return").id;
  setSlot(*s.mixerTrack(ret), 0, "gl.reverb");
  std::vector<ObjectId> buses;
  const int lat[] = {64, 300, 1024, 0};
  for (int i = 0; i < 8; ++i) {
    MixerTrack& t = addTrack(s, "Bus " + std::to_string(i + 1));
    setSlot(t, 0, "gl.comp");
    setSlot(t, 1, "gl.eq");
    t.latencyOffset = lat[i % 4];
    t.sends.push_back({ret, 0.3f, false});
    buses.push_back(t.id);
  }
  // Bus 1 keys Bus 2's compressor.
  s.mixerTrack(buses[0])->sends.push_back({buses[1], 1.0f, true});
  for (int i = 0; i < 32; ++i) {
    MixerTrack& t = addTrack(s, "Ins " + std::to_string(i + 1), buses[static_cast<size_t>(i / 4)]);
    const ObjectId tid = t.id;
    Channel& ch = addChannel(s, "Bus synth " + std::to_string(i + 1), i % 4 == 0 ? "gl.keys" : "gl.synth", tid);
    ch.gain = 0.3f;
    s.patterns[0].notes[ch.id] = busyNotes(s, 4, 1, 40 + i, rng);
  }
}

// ---------------------------------------------------------------- project sizes

struct Size {
  int channels, clips, notes, tracks, effects, automations, bars, rooms, scenes, checkpoints;
};

void makeSized(Song& s, const Size& z, Rng& rng) {
  s.tracks.resize(std::max<size_t>(s.tracks.size(), 48));
  // Mixer: tracks with built-in effects.
  std::vector<ObjectId> tracks;
  for (int i = 0; i < z.tracks; ++i) {
    MixerTrack& t = addTrack(s, "Track " + std::to_string(i + 1));
    for (int k = 0; k < z.effects; ++k) setSlot(t, k, kEffects[static_cast<size_t>(i + k) % 6]);
    t.volume = 0.6f + 0.2f * rng.unit();
    tracks.push_back(t.id);
  }
  // Stage rooms.
  for (int r = 0; r < z.rooms; ++r) {
    StageSettings room;
    room.id = s.allocateId();
    room.name = "Room " + std::to_string(r + 1);
    room.width = 0.8f + 0.1f * static_cast<float>(r);
    if (r == 0) s.stage = room;
    else s.stageRooms.push_back(room);
  }
  // Channels, round-robin over the tracks.
  for (int i = 0; i < z.channels; ++i) {
    const char* type = kInstruments[static_cast<size_t>(i) % 8];
    Channel& c = addChannel(s, std::string(type + 3) + " " + std::to_string(i + 1), type,
                            tracks.empty() ? kNoId : tracks[static_cast<size_t>(i) % tracks.size()]);
    c.gain = 0.4f + 0.4f * rng.unit();
    c.pan = rng.unit() * 2.f - 1.f;
  }
  // A snapshot of the song so far (channels and mixer, no notes) for the checkpoints.
  std::shared_ptr<const std::string> snap;
  if (z.checkpoints > 0) snap = std::make_shared<const std::string>(projectToText(s));
  // Patterns: as many as there are clips / 4, notes spread evenly, 2 to 6 channels each.
  const int patterns = std::max(1, z.clips / 4);
  s.patterns.clear();
  const int perPattern = std::max(1, z.notes / patterns);
  const Tick step = s.beatTicks() / 4;
  for (int pi = 0; pi < patterns; ++pi) {
    Pattern& p = addPattern(s, "Pattern " + std::to_string(pi + 1), 4);
    const int nch = rng.range(2, 6);
    for (int k = 0; k < nch; ++k) {
      const Channel& c = s.channels[static_cast<size_t>(rng.range(0, static_cast<int>(s.channels.size()) - 1))];
      std::vector<Note>& ns = p.notes[c.id];
      const int count = perPattern / nch + (k < perPattern % nch ? 1 : 0);
      for (int n = 0; n < count; ++n) {
        Note note;
        note.start = static_cast<Tick>(rng.range(0, 63)) * step;
        note.length = step * rng.range(1, 4);
        note.pitch = rng.range(36, 84);
        note.velocity = rng.range(60, 120);
        ns.push_back(note);
      }
      std::sort(ns.begin(), ns.end(), [](const Note& x, const Note& y) { return x.start < y.start || (x.start == y.start && x.pitch < y.pitch); });
    }
  }
  // Arrangement: the clips over `bars`, on the first 32 tracks, 4 bars each.
  const Tick bar = s.barTicks();
  const int slotsPerTrack = std::max(1, z.bars / 4);
  for (int k = 0; k < z.clips; ++k) {
    Clip c;
    c.id = s.allocateId();
    c.pattern = s.patterns[static_cast<size_t>(k) % s.patterns.size()].id;
    c.track = (k / slotsPerTrack) % 32;
    c.start = static_cast<Tick>((k % slotsPerTrack) * 4) * bar;
    s.playlist.push_back(c);
  }
  // Automation clips: track volumes, a long sweep each, placed on tracks 33 and up.
  for (int a = 0; a < z.automations; ++a) {
    AutomationClip ac;
    ac.id = s.allocateId();
    ac.name = "Volume " + std::to_string(a + 1);
    const ParamId target = mixerParam(tracks.empty() ? s.masterId() : tracks[static_cast<size_t>(a) % tracks.size()], MixerParam::Volume);
    ac.owner = target.owner;
    ac.index = target.index;
    for (int k = 0; k <= 16; ++k) {
      AutoPoint pt;
      pt.pos = static_cast<Tick>(k) * bar;
      pt.value = 0.3f + 0.5f * rng.unit();
      ac.points.push_back(pt);
    }
    Clip c;
    c.id = s.allocateId();
    c.kind = ClipKind::Automation;
    c.source = ac.id;
    c.track = 32 + a % 16;
    c.start = static_cast<Tick>((a / 16) * 16) * bar % (static_cast<Tick>(z.bars) * bar);
    c.length = 16 * bar;
    s.automations.push_back(std::move(ac));
    s.playlist.push_back(c);
  }
  for (int i = 0; i < z.scenes; ++i) {
    SceneInfo sc;
    sc.name = "Scene " + std::to_string(i + 1);
    sc.color = 0x406080u + static_cast<Rgb>(i) * 0x050403u;
    s.live.scenes.push_back(sc);
  }
  for (int i = 0; i < z.checkpoints; ++i) {
    HistoryCheckpoint cp;
    cp.id = "bench-" + std::to_string(i + 1);
    cp.name = "Checkpoint " + std::to_string(i + 1);
    cp.timestampIso = "2026-12-06T12:" + std::string(i < 10 ? "0" : "") + std::to_string(i) + ":00Z";
    cp.summary = "bench";
    cp.channelCount = static_cast<int>(s.channels.size());
    cp.snapshot = snap;
    s.historyCheckpoints.push_back(cp);
  }
  s.info.title = "Bench";
}

bool writeSamples(Song& s, const std::string& dir, int count, Rng& rng, std::string* err) {
  std::error_code ec;
  std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
  const ObjectId track = s.mixer.size() > 1 ? s.mixer[1].id : s.masterId();
  const int sr = 44100;
  const size_t frames = static_cast<size_t>(sr) * 17 / 4;  // 4.25 s, stereo 16-bit: about 0.75 MB a file
  for (int i = 0; i < count; ++i) {
    AudioBuffer b(2, frames);
    const double f = 55.0 * std::pow(2.0, rng.range(0, 36) / 12.0);
    for (size_t n = 0; n < frames; ++n) {
      const double t = static_cast<double>(n) / sr;
      const float v = static_cast<float>(0.4 * std::sin(6.283185307179586 * f * t) * std::exp(-t * 0.6));
      b.at(0, n) = v;
      b.at(1, n) = v * 0.9f;
    }
    const std::string path = (std::filesystem::u8path(dir) / ("bench_" + std::to_string(i + 1) + ".wav")).u8string();
    // exempt: dev benchmark audio (synthetic, not from the project)
    if (!writeWav(path, b, sr, 16)) {
      if (err) *err = "cannot write " + path;
      return false;
    }
    Channel& c = addChannel(s, "Sample " + std::to_string(i + 1), "gl.sampler", track);
    c.plugin.data = path;
  }
  return true;
}

std::string filler(size_t bytes, Rng& rng) {
  static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out(bytes, 'A');
  for (char& c : out) c = kB64[rng.next() % 64];
  return out;
}

}  // namespace

const std::vector<std::string>& names() {
  static const std::vector<std::string> n{"M", "L", "XL", "light", "wide", "deep", "bus"};
  return n;
}

bool isEngineSet(const std::string& name) { return name == "light" || name == "wide" || name == "deep" || name == "bus"; }

bool make(const std::string& name, Song& out, std::string* err, const std::string& sampleDir, uint32_t seed) {
  Rng rng(seed);
  if (isEngineSet(name)) {
    Song s = base(128.0);
    if (name == "light") makeLight(s, rng);
    else if (name == "wide") makeWide(s, rng);
    else if (name == "deep") makeDeep(s, rng);
    else makeBus(s, rng);
    s.info.title = "Bench " + name;
    out = std::move(s);
    return true;
  }
  if (name == "M" || name == "L" || name == "XL") {
    if (name == "XL" && sampleDir.empty()) {
      if (err) *err = "XL needs a folder for its samples";
      return false;
    }
    const Size m{60, 400, 20000, 40, 3, 10, 400, 1, 4, 0};
    const Size l{200, 2000, 100000, 120, 4, 60, 900, 4, 16, 20};  // 900 bars at 120 BPM: 30 minutes
    Song s = base(120.0);
    makeSized(s, name == "M" ? m : l, rng);
    if (name == "XL") {
      if (!writeSamples(s, sampleDir, 400, rng, err)) return false;
      s.flOrigin.blobs["bench"] = filler(size_t{16} << 20, rng);
      for (int k = 0; k < 2; ++k) {
        Channel& c = addChannel(s, "Missing plugin " + std::to_string(k + 1), "clap:org.gridline.bench.missing", kNoId);
        c.plugin.data = filler(size_t{5} << 20, rng);
      }
    }
    out = std::move(s);
    return true;
  }
  if (err) *err = "unknown bench project \"" + name + "\"";
  return false;
}

size_t noteCount(const Song& s) {
  size_t n = 0;
  for (const auto& p : s.patterns)
    for (const auto& kv : p.notes) n += kv.second.size();
  return n;
}

}  // namespace gl::benchsongs
