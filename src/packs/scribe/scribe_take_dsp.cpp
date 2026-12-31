// Gridline - "scribe" pack: what a Scribe instrument's take can become, on the document alone (scribe_take.h).
#include "scribe_take.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <set>
#include "../../core/Automation.h"
#include "../../core/Document.h"
#include "../../core/HeldFeatures.h"
#include "../../core/PluginInfo.h"
#include "../../core/Song.h"
#include "../../core/SongTools.h"
#include "../../engine/Export.h"
#include "../../core/ClampSafe.h"
#include "../../engine/ProvenanceRender.h"
#include "../../engine/Sample.h"
#include "../../engine/pitch/ScribeLink.h"
#include "../../core/MenuOps.h"
#include "../../engine/ClipOps.h"
#include "scribe.h"
#include "scribe_song.h"
#include "../../core/ClampSafe.h"

namespace fs = std::filesystem;

namespace gl::packs::scribe::take {

namespace {

namespace lk = pitch::link;
namespace sm = pitch::scribe;

void say(std::string* why, const std::string& w) {
  if (why) *why = w;
}

ObjectId plainChannel(Document& d, const std::string& type, const std::string& data) {
  const ObjectId id = d.addChannel("", type);
  if (id != kNoId) d.editChannel(id, "", [&](Channel& c) { c.plugin.data = data; });
  return id;
}

// A playlist track with nothing on it in [a, b) (the first one from the top), or one past the last.
int freeTrack(const Song& s, Tick a, Tick b) {
  const int n = static_cast<int>(s.tracks.size());
  for (int t = 0; t < n; ++t) {
    bool used = false;
    for (const Clip& c : s.playlist)
      if (c.track == t && c.start < b && c.start + s.clipLength(c) > a) used = true;
    if (!used && !s.tracks[static_cast<size_t>(t)].locked) return t;
  }
  return std::min(n, kMaxPlaylistTracks - 1);
}

Tick tickAt(const Song& s, double beat) { return static_cast<Tick>(std::llround(beat * std::max(1, s.ppq))); }

// The song ticks of [startBeat, startBeat + seconds) through the song's tempo map.
Tick lengthTicks(const Song& s, double startBeat, double seconds) {
  TempoMap map;
  map.build(s);
  const double t0 = startBeat * std::max(1, s.ppq);
  const double t1 = map.tickAtSeconds(map.secondsAt(t0) + std::max(0.0, seconds));
  return std::max<Tick>(1, static_cast<Tick>(std::llround(t1 - t0)));
}

std::string safeName(std::string n) {
  if (n.empty()) n = "Scribe";
  for (char& k : n)
    if (k == '/' || k == '\\' || k == ':' || k == '*' || k == '?' || k == '"' || k == '<' || k == '>' || k == '|') k = '_';
  return n;
}

// A file name in `dir` that is not taken yet: "<base>.wav", "<base> 2.wav", ...
std::string freshPath(const std::string& dir, const std::string& base) {
  std::error_code ec;
  for (int k = 1; k < 1000; ++k) {
    const fs::path p = fs::path(dir) / (k == 1 ? base + ".wav" : base + " " + std::to_string(k) + ".wav");
    if (!fs::exists(p, ec)) return p.string();
  }
  return (fs::path(dir) / (base + ".wav")).string();
}

// The seconds of `data` Scribe plays: [offset, end), end 0 = the file's end.
double spanSeconds(const Plugin& p) {
  if (p.end > p.offset) return p.end - p.offset;
  const SamplePtr src = sampleCache().get(p.data);
  return src ? std::max(0.0, src->seconds() - p.offset) : 0.0;
}

}  // namespace

bool read(const Song& s, ObjectId channel, Plugin& p) {
  const Channel* ch = s.channel(channel);
  if (!ch || ch->plugin.type != kType) return false;
  auto par = [&](int k, double def) {
    return k < static_cast<int>(ch->plugin.params.size()) ? static_cast<double>(ch->plugin.params[static_cast<size_t>(k)]) : def;
  };
  p.channel = channel;
  p.data = ch->plugin.data;
  p.model = ch->plugin.model;
  p.name = ch->name;
  p.bypass = par(PBypass, 0) >= 0.5;
  p.follow = par(PFollow, 1) >= 0.5;
  p.levelDb = std::clamp(par(PLevel, 0), -24.0, 12.0);
  p.startBeat = std::clamp(par(PStartBeat, 0), 0.0, 16384.0);
  p.offset = std::clamp(par(POffset, 0), 0.0, 3600.0);
  p.end = std::clamp(par(PEnd, 0), 0.0, 3600.0);
  p.fadeIn = std::clamp(par(PFadeIn, 0), 0.0, 10000.0) / 1000.0;
  p.fadeOut = std::clamp(par(PFadeOut, 0), 0.0, 10000.0) / 1000.0;
  p.mixer = ch->mixerTrack;
  return true;
}

bool renderSpan(const Song& s, ObjectId channel, AudioBuffer& out, double& sampleRate, std::string* why) {
  Plugin p;
  if (!read(s, channel, p)) return say(why, "not a Scribe channel"), false;
  if (p.data.empty()) return say(why, "this Scribe has no audio"), false;
  const SamplePtr src = sampleCache().get(p.data);
  if (!src || src->frames() == 0) return say(why, "cannot read the audio file"), false;
  SamplePtr play = src;
  if (!p.bypass && !p.model.empty()) {  // the take as the engine plays it (the same render, waited for)
    const lk::SongKeysScope keys(ops::harmonyTimeline(s, std::numeric_limits<int32_t>::max()), s.ppq);  // K-477 H5
    const SamplePtr t = lk::Service::get().takeForModelText(lk::pluginOwner(p.data, channel), p.model, src, true, p.follow ? p.startBeat : -1.0);
    if (t && t->frames() > 0) play = t;
  }
  sampleRate = play->sampleRate > 0 ? play->sampleRate : 44100.0;
  const auto frames = static_cast<int64_t>(play->frames());
  const int64_t a = gl::clampSafe<int64_t>(std::llround(p.offset * sampleRate), 0, frames);
  const int64_t b = p.end > p.offset ? gl::clampSafe<int64_t>(std::llround(p.end * sampleRate), a, frames) : frames;
  if (b <= a) return say(why, "the audio's part Scribe plays is empty"), false;
  out.resize(2, static_cast<size_t>(b - a));
  float* l = out.plane(0);
  float* r = out.plane(1);
  for (int64_t i = a; i < b; ++i) {
    l[i - a] = play->left[static_cast<size_t>(i)];
    r[i - a] = play->right[static_cast<size_t>(i)];
  }
  return true;
}

bool writeSpan(const Song& s, ObjectId channel, const std::string& path, std::string* why) {
  AudioBuffer buf;
  double sr = 0;
  if (!renderSpan(s, channel, buf, sr, why)) return false;
  std::error_code ec;
  if (fs::path(path).has_parent_path()) fs::create_directories(fs::path(path).parent_path(), ec);
  std::string err;
  if (!writeWavFile(path, buf, static_cast<int>(std::lround(sr)), 32, {}, &err)) return say(why, err.empty() ? "cannot write the file" : err), false;  // origin: map
  {  // K-321 c: Scribe plays its audio's part [offset, end) second for second (pitch only): an exact map
    Plugin p;
    if (read(s, channel, p) && sr > 0) {
      const SamplePtr src = sampleCache().get(p.data);
      const double len = src ? src->seconds() : 0.0;
      const double a = clampSafe(p.offset, 0.0, len), b = p.end > p.offset ? clampSafe(p.end, a, len) : len;
      prov::write(path, prov::linear(p.data, a, b, static_cast<double>(buf.frames) / sr, false, "scribe", nullptr, len));
    }
  }
  return true;
}

ObjectId renderInPlace(Document& d, ObjectId channel, const std::string& dir, std::string* why) {
  Plugin p;
  if (!read(d.song(), channel, p)) return say(why, "not a Scribe channel"), kNoId;
  const std::string path = freshPath(dir, safeName(p.name) + " (render)");
  if (!writeSpan(d.song(), channel, path, why)) return kNoId;
  const SamplePtr file = sampleCache().get(path);
  const double secs = file ? file->seconds() : 0.0;
  if (secs <= 0) return say(why, "the rendered file is empty"), kNoId;
  d.beginGroup("render Scribe in place");
  const ObjectId ch = d.addChannel(p.name + " (render)", "gl.sampler");
  ObjectId clip = kNoId;
  if (ch != kNoId) {
    d.editSong("render Scribe in place", [&](Song& s) {
      Channel* c = s.channel(ch);
      if (!c) return;
      c->plugin.data = path;
      c->audioClip = true;
      c->mixerTrack = p.mixer;
      prov::rememberFile(s, path);  // K-321 c: the project keeps the render's trail
      const Tick start = tickAt(s, p.startBeat), len = lengthTicks(s, p.startBeat, secs);
      Clip k;
      k.id = s.allocateId();
      k.kind = ClipKind::Audio;
      k.source = ch;
      k.start = start;
      k.length = len;
      k.track = freeTrack(s, start, start + len);
      k.gain = static_cast<float>(std::pow(10.0, p.levelDb / 20.0));
      k.fadeIn = p.fadeIn, k.fadeInManual = p.fadeIn > 0;
      k.fadeOut = p.fadeOut, k.fadeOutManual = p.fadeOut > 0;
      if (k.track >= static_cast<int>(s.tracks.size())) s.tracks.resize(static_cast<size_t>(k.track) + 1);
      s.playlist.push_back(k);
      clip = k.id;
      if (Channel* sc = s.channel(channel)) sc->muted = true;
    });
  }
  d.endGroup();
  if (clip == kNoId) say(why, "could not add the clip");
  return clip;
}

ObjectId placeOnPlaylist(Document& d, ObjectId channel, std::string* why) {
  Plugin p;
  if (!read(d.song(), channel, p)) return say(why, "not a Scribe channel"), kNoId;
  if (p.data.empty()) return say(why, "this Scribe has no audio"), kNoId;
  const double secs = spanSeconds(p);
  if (secs <= 0) return say(why, "cannot read the audio file"), kNoId;
  sm::Model m;
  Json j;
  const bool hasModel = !p.model.empty() && jsonParse(p.model, j) && sm::fromJson(j, m);
  lk::ClipLink l;
  l.bypass = p.bypass;
  const std::string link = hasModel ? lk::clipLinkText(l, m) : lk::newClipLinkText();
  d.beginGroup("place Scribe on the playlist");
  const ObjectId ch = d.addChannel(p.name, "gl.sampler");
  ObjectId clip = kNoId;
  if (ch != kNoId) {
    d.editSong("place Scribe on the playlist", [&](Song& s) {
      Channel* c = s.channel(ch);
      if (!c) return;
      c->plugin.data = p.data;
      c->audioClip = true;
      c->mixerTrack = p.mixer;
      const Tick start = tickAt(s, p.startBeat), len = lengthTicks(s, p.startBeat, secs);
      Clip k;
      k.id = s.allocateId();
      k.kind = ClipKind::Audio;
      k.source = ch;
      k.start = start;
      k.length = len;
      k.track = freeTrack(s, start, start + len);
      k.audioStart = p.offset;
      k.audioEnd = p.end > p.offset ? p.end : 0.0;
      k.gain = static_cast<float>(std::pow(10.0, p.levelDb / 20.0));
      k.fadeIn = p.fadeIn, k.fadeInManual = p.fadeIn > 0;
      k.fadeOut = p.fadeOut, k.fadeOutManual = p.fadeOut > 0;
      k.scribe = link;  // (the notes go with it: the clip link plays the same edits)
      if (k.track >= static_cast<int>(s.tracks.size())) s.tracks.resize(static_cast<size_t>(k.track) + 1);
      s.playlist.push_back(k);
      clip = k.id;
      if (Channel* sc = s.channel(channel)) sc->muted = true;
    });
  }
  d.endGroup();
  if (clip == kNoId) say(why, "could not add the clip");
  return clip;
}

ObjectId notesToPattern(Document& d, ObjectId channel, const std::string& instrument, std::string* why, const MakeChannel& make) {
  Plugin p;
  if (!read(d.song(), channel, p)) return say(why, "not a Scribe channel"), kNoId;
  sm::Model m;
  Json j;
  if (p.model.empty() || !jsonParse(p.model, j) || !sm::fromJson(j, m)) return say(why, "no notes found yet"), kNoId;
  const double sr = m.src.sampleRate > 0 ? m.src.sampleRate : 44100.0;
  TempoMap map;
  map.build(d.song());
  const int ppq = std::max(1, d.song().ppq);
  const double startTick = p.startBeat * ppq;
  const double base = map.secondsAt(startTick);
  auto tickOf = [&](double sec) { return map.tickAtSeconds(base + (sec - p.offset)); };
  std::vector<Note> notes;
  for (const sm::NoteEdit& n : m.notes) {
    if (!n.on || n.noise) continue;
    const double s0 = static_cast<double>(n.t0 + n.o0) / sr, s1 = static_cast<double>(n.t1 + n.o1) / sr;
    if (s1 <= p.offset || (p.end > p.offset && s0 >= p.end)) continue;  // (outside the part Scribe plays)
    const double a = tickOf(std::max(s0, p.offset)), b = tickOf(p.end > p.offset ? std::min(s1, p.end) : s1);
    Note x;
    x.start = static_cast<Tick>(std::llround(a - startTick));
    x.length = std::max<Tick>(1, static_cast<Tick>(std::llround(b - a)));
    x.pitch = std::clamp(static_cast<int>(std::lround(sm::targetCentre(m, n))), 0, 127);
    x.velocity = std::clamp(static_cast<int>(std::lround(100.0 * std::pow(10.0, n.gainDb / 20.0))), 1, 127);
    notes.push_back(x);
  }
  if (notes.empty()) return say(why, "no notes to put in a pattern"), kNoId;
  Tick last = 0;
  for (const Note& x : notes) last = std::max(last, x.start + x.length);
  const int bars = std::max(1, static_cast<int>((last + ppq * 4 - 1) / (ppq * 4)));
  d.beginGroup("Scribe notes to a pattern");
  const ObjectId ch = make ? make(d, instrument, std::string()) : plainChannel(d, instrument, std::string());
  if (ch == kNoId) {
    d.endGroup();
    return say(why, "could not add the channel"), kNoId;
  }
  d.editChannel(ch, "Scribe notes to a pattern", [&](Channel& c) {
    c.name = p.name + " (notes)";
    c.mixerTrack = p.mixer;
  });
  const ObjectId pat = d.addPattern(p.name + " notes", bars);
  if (pat != kNoId) {
    d.editSong("Scribe notes to a pattern", [&](Song& s) {
      for (Pattern& pt : s.patterns)
        if (pt.id == pat) pt.notes[ch] = notes;
    });
    const Tick start = static_cast<Tick>(std::llround(startTick));
    d.addClip(pat, freeTrack(d.song(), start, start + last), start);
  }
  d.endGroup();
  return ch;
}

bool loadAudio(Document& d, ObjectId channel, const std::string& path) {
  const Channel* ch = d.song().channel(channel);
  if (!ch || ch->plugin.type != kType || path.empty()) return false;
  return d.editChannel(channel, "load audio into Scribe", [&](Channel& c) {
    c.plugin.data = path;
    c.plugin.model.clear();  // a new take: found afresh
    if (c.plugin.params.size() < static_cast<size_t>(PCount)) c.plugin.params.resize(PCount, 0.f);
    for (int k : {static_cast<int>(POffset), static_cast<int>(PEnd), static_cast<int>(PFadeIn), static_cast<int>(PFadeOut)})
      c.plugin.params[static_cast<size_t>(k)] = 0.f;  // (the whole new file)
  });
}

ObjectId newScribe(Document& d, ObjectId beside, const std::string& path, int insertAt, const MakeChannel& make) {
  const Channel* b = d.song().channel(beside);
  if (path.empty() || !held::scribe()) return kNoId;
  const ObjectId mixer = b ? b->mixerTrack : kNoId;
  const int group = b ? b->group : -1;
  d.beginGroup("new Scribe");
  const ObjectId id = make ? make(d, kType, path) : plainChannel(d, kType, path);
  if (id != kNoId) {
    d.editChannel(id, "new Scribe", [&](Channel& x) {
      x.plugin.data = path;
      if (b) x.mixerTrack = mixer, x.group = group;
    });
    const int at = insertAt >= 0 ? insertAt : b ? d.song().channelIndex(beside) + 1 : -1;
    if (at >= 0) d.moveChannel(id, std::min(at, static_cast<int>(d.song().channels.size()) - 1));
  }
  d.endGroup();
  return id;
}

bool loadTake(Document& d, ObjectId channel, ObjectId clip) {
  const Song& s = d.song();
  const Channel* sc = s.channel(channel);
  const Clip* c = s.clip(clip);
  const Channel* src = c && c->kind == ClipKind::Audio ? s.channel(c->source) : nullptr;
  if (!sc || sc->plugin.type != kType || !src || src->plugin.data.empty()) return false;
  const std::string path = src->plugin.data;
  const double beat = static_cast<double>(c->start) / std::max(1, s.ppq);
  const double from = c->audioStart, to = c->audioEnd > c->audioStart ? c->audioEnd : 0.0;
  d.beginGroup("load take into Scribe");
  d.editChannel(channel, "load take into Scribe", [&](Channel& x) {
    if (x.plugin.data != path) x.plugin.model.clear();  // (another take: its notes found afresh)
    x.plugin.data = path;
    if (x.plugin.params.size() < static_cast<size_t>(PCount)) x.plugin.params.resize(PCount, 0.f);
    x.plugin.params[PStartBeat] = static_cast<float>(beat);
    x.plugin.params[POffset] = static_cast<float>(from);
    x.plugin.params[PEnd] = static_cast<float>(to);
    x.plugin.params[PFadeIn] = x.plugin.params[PFadeOut] = 0.f;
  });
  d.editClip(clip, "load take into Scribe", [](Clip& x) { x.muted = true; });  // (kept on the playlist, silent)
  d.endGroup();
  return true;
}

std::vector<ObjectId> takesOf(const Song& s, ObjectId channel, ObjectId* current) {
  std::vector<ObjectId> out;
  if (current) *current = kNoId;
  const Channel* sc = s.channel(channel);
  if (!sc || sc->plugin.type != kType || sc->plugin.data.empty()) return out;
  const Clip* now = nullptr;
  for (const Clip& c : s.playlist)
    if (const Channel* ch = c.kind == ClipKind::Audio && c.takeGroup != kNoId ? s.channel(c.source) : nullptr; ch && ch->plugin.data == sc->plugin.data) {
      now = &c;
      break;
    }
  if (!now) return out;
  if (current) *current = now->id;
  std::vector<const Clip*> v;
  for (const Clip& c : s.playlist)
    if (c.kind == ClipKind::Audio && c.takeGroup == now->takeGroup) v.push_back(&c);
  std::sort(v.begin(), v.end(), [](const Clip* x, const Clip* y) { return x->take != y->take ? x->take < y->take : x->id < y->id; });
  for (const Clip* c : v) out.push_back(c->id);
  return out;
}

ObjectId sendClip(Document& d, ObjectId clip, ObjectId scribe, int insertAt, const std::string& dir, double sampleRate, std::string* why,
                  const MakeChannel& make) {
  if (!held::scribe()) return say(why, "Scribe is not offered"), kNoId;
  auto audioOf = [&d](ObjectId id) -> const Clip* {
    const Clip* c = d.song().clip(id);
    const Channel* ch = c && c->kind == ClipKind::Audio ? d.song().channel(c->source) : nullptr;
    return ch && !ch->plugin.data.empty() ? c : nullptr;
  };
  if (!audioOf(clip)) return say(why, "not an audio clip with a file"), kNoId;
  if (scribe != kNoId) {
    const Channel* sc = d.song().channel(scribe);
    if (!sc || sc->plugin.type != kType) return say(why, "not a Scribe channel"), kNoId;
  }
  d.beginGroup(scribe == kNoId ? "send to Scribe" : "clip into Scribe");
  // A stretched, pitched, reversed, looped or warped clip: its sound as a file first (Scribe plays the file
  // forwards at its own rate), in the same undo step.
  if (!plainRate(d.song(), *audioOf(clip))) {
    ObjectId nid = kNoId;
    std::error_code ec;
    if (!dir.empty()) fs::create_directories(dir, ec);
    if (!dir.empty()) d.editSong("consolidate clip for Scribe", [&](Song& x) { nid = consolidateClips(x, {clip}, dir, sampleRate > 0 ? sampleRate : 44100.0, true); });
    if (nid == kNoId || !audioOf(nid)) {
      d.cancelGroup();
      return say(why, "the clip could not be made into a file to find its notes in"), kNoId;
    }
    clip = nid;
  }
  const Song& s = d.song();
  const Clip* c = audioOf(clip);
  const Channel* ch = s.channel(c->source);
  sm::Model m;
  const std::string model = lk::clipModel(c->scribe, m) ? jsonCompact(sm::toJson(m)) : std::string();
  const std::string path = ch->plugin.data, name = ch->name;
  std::vector<float> params;
  sendParams(s, *c, params);
  ObjectId target = scribe;
  if (target == kNoId) {
    target = make ? make(d, kType, path) : plainChannel(d, kType, path);
    if (target != kNoId && insertAt >= 0) d.moveChannel(target, std::min(insertAt, static_cast<int>(d.song().channels.size()) - 1));
  }
  if (target == kNoId) {
    d.cancelGroup();
    return say(why, "could not add the Scribe channel"), kNoId;
  }
  d.editChannel(target, scribe == kNoId ? "send to Scribe" : "clip into Scribe", [&](Channel& x) {
    if (scribe == kNoId) x.name = name + " (Scribe)";
    x.plugin.data = path;
    x.plugin.model = model;
    if (x.plugin.params.size() < static_cast<size_t>(PCount)) x.plugin.params.resize(PCount, 0.f);
    for (int k : kSendParams) x.plugin.params[static_cast<size_t>(k)] = params[static_cast<size_t>(k)];
  });
  d.editClip(clip, "send to Scribe", [](Clip& x) { x.muted = true; });
  d.endGroup();
  return target;
}

std::set<ObjectId>& recordTargets() {
  static std::set<ObjectId> v;
  return v;
}

bool armRecord(Document& d, ObjectId channel, bool on, std::string* why) {
  const Song& s = d.song();
  const Channel* ch = s.channel(channel);
  if (!held::scribe() || !ch || ch->plugin.type != kType) return say(why, "not a Scribe channel"), false;
  if (!on) {
    recordTargets().erase(channel);
    const ObjectId mt = ch->mixerTrack;
    if (const MixerTrack* m = s.mixerTrack(mt); m && m->armed && mt != s.masterId())
      d.editSong("disarm Scribe's track", [mt](Song& x) {
        if (MixerTrack* k = x.mixerTrack(mt)) k->armed = false;
      });
    return true;
  }
  ObjectId mt = ch->mixerTrack;
  d.beginGroup("record into Scribe");
  if (mt == kNoId || mt == s.masterId() || !s.mixerTrack(mt)) {  // (the master records nothing: a free insert of its own)
    mt = ops::freeMixerTrack(s);
    if (mt == kNoId) {
      d.cancelGroup();
      return say(why, "no free mixer track to record on"), false;
    }
    d.editChannel(channel, "record into Scribe", [mt](Channel& x) { x.mixerTrack = mt; });
  }
  if (const MixerTrack* m = d.song().mixerTrack(mt); m && m->recordSafe) {
    d.cancelGroup();
    return say(why, "its mixer track is record safe; turn that off to record into Scribe"), false;
  }
  d.editSong("record into Scribe", [mt](Song& x) {
    if (MixerTrack* k = x.mixerTrack(mt)) {
      k->armed = true;
      if (k->input < 0 && k->recPoint == 0) k->input = 0;  // (no input chosen yet: the first)
    }
  });
  d.endGroup();
  recordTargets().insert(channel);
  return true;
}

namespace {

int channelNumber(const Song& s, ObjectId id) { return s.channelIndex(id) + 1; }

const Channel* scribeArg(const Song& s, const Json& a, std::string& err) {
  const Json* n = a.find("channel");
  const long long k = n && n->type == Json::Type::Number ? std::llround(n->number) : 0;
  if (k < 1 || k > static_cast<long long>(s.channels.size())) {
    err = "give channel: a Scribe's number in the channel rack (1 = first)";
    return nullptr;
  }
  const Channel* c = &s.channels[static_cast<size_t>(k - 1)];
  if (c->plugin.type != kType) {
    err = "channel " + std::to_string(k) + " is not a Scribe";
    return nullptr;
  }
  return c;
}

std::string textArg(const Json& a, const char* k, const std::string& def = std::string()) {
  const Json* v = a.find(k);
  return v && v->type == Json::Type::String ? v->str : def;
}

Result failR(const std::string& e) {
  Result r;
  r.error = e;
  return r;
}

Result okR(Json data, std::string summary) {
  Result r;
  r.ok = true;
  r.data = std::move(data);
  r.summary = std::move(summary);
  return r;
}

Json boolJ(bool v) {
  Json j;
  j.type = Json::Type::Bool;
  j.boolean = v;
  return j;
}

Json obj(std::initializer_list<std::pair<const char*, Json>> kv) {
  Json j = Json::makeObject();
  for (const auto& [k, v] : kv) j.object[k] = v;
  return j;
}

}  // namespace

Result run(Document& d, const std::string& op, const Json& a, const Context& ctx) {
  if (!held::scribe()) return failR("Scribe is not offered");
  std::string err;
  const Song& s = d.song();
  if (op == "send_clip") {
    const Json* cl = a.find("clip");
    const ObjectId clip = cl && cl->type == Json::Type::Number ? static_cast<ObjectId>(std::llround(cl->number)) : kNoId;
    if (clip == kNoId || !s.clip(clip)) return failR("give clip: an audio clip's id (get_playlist lists them)");
    ObjectId into = kNoId;
    if (a.find("channel")) {
      const Channel* c = scribeArg(s, a, err);
      if (!c) return failR(err);
      into = c->id;
    }
    const ObjectId id = sendClip(d, clip, into, -1, ctx.renderDir, ctx.sampleRate, &err, ctx.make);
    if (id == kNoId) return failR(err);
    return okR(obj({{"channel", Json::makeNumber(channelNumber(d.song(), id))}}), into == kNoId ? "sent the clip to a new Scribe" : "sent the clip into the Scribe");
  }
  const Channel* c = scribeArg(s, a, err);
  if (!c) return failR(err);
  const ObjectId ch = c->id;
  if (op == "load_audio") {
    std::string path;
    if (!ctx.readPath) return failR("loading files is not offered here");
    if (!ctx.readPath(textArg(a, "path"), path, err)) return failR(err);
    if (textArg(a, "mode", "replace") == "new") {
      const ObjectId id = newScribe(d, ch, path, -1, ctx.make);
      if (id == kNoId) return failR("could not add the Scribe channel");
      return okR(obj({{"channel", Json::makeNumber(channelNumber(d.song(), id))}}), "a new Scribe with the audio");
    }
    if (!loadAudio(d, ch, path)) return failR("could not load the audio");
    return okR(obj({{"channel", Json::makeNumber(channelNumber(d.song(), ch))}}), "loaded the audio into the Scribe (its notes are found afresh)");
  }
  if (op == "record") {
    const Json* arm = a.find("arm");
    const bool on = !arm || arm->type != Json::Type::Bool || arm->boolean;
    if (!armRecord(d, ch, on, &err)) return failR(err);
    const Channel* k = d.song().channel(ch);
    const MixerTrack* m = k ? d.song().mixerTrack(k->mixerTrack) : nullptr;
    return okR(obj({{"armed", boolJ(on)}, {"mixer", Json::makeNumber(k ? d.song().mixerIndex(k->mixerTrack) : 0)}, {"input", Json::makeNumber(m ? m->input + 1 : 0)}}),
               on ? "armed: the next recording on its mixer track loads into the Scribe" : "disarmed");
  }
  if (op == "export_audio") {
    std::string path;
    if (!ctx.writePath) return failR("writing files is not offered here");
    if (!ctx.writePath(textArg(a, "path"), path, err)) return failR(err);
    if (!writeSpan(s, ch, path, &err)) return failR(err);
    return okR(obj({{"path", Json::makeString(path)}}), "exported the take");
  }
  if (op == "render") {
    const std::string to = textArg(a, "to", "clip");
    ObjectId clip = kNoId;
    if (to == "playlist") {
      clip = placeOnPlaylist(d, ch, &err);
    } else if (to == "clip") {
      if (ctx.renderDir.empty()) return failR("save the project first: the rendered file goes in its folder");
      clip = renderInPlace(d, ch, ctx.renderDir, &err);
    } else {
      return failR("to: clip (render in place) or playlist (a clip that keeps the notes)");
    }
    if (clip == kNoId) return failR(err);
    return okR(obj({{"clip", Json::makeNumber(clip)}}), to == "playlist" ? "placed on the playlist (the clip keeps the notes); the Scribe is muted"
                                                                       : "rendered in place; the Scribe is muted");
  }
  if (op == "to_pattern") {
    const ObjectId id = notesToPattern(d, ch, textArg(a, "instrument", "gl.synth"), &err, ctx.make);
    if (id == kNoId) return failR(err);
    return okR(obj({{"channel", Json::makeNumber(channelNumber(d.song(), id))}}), "the notes are in a pattern on a new channel");
  }
  if (op == "takes" || op == "load_take") {
    if (op == "load_take") {
      const Json* cl = a.find("clip");
      const ObjectId clip = cl && cl->type == Json::Type::Number ? static_cast<ObjectId>(std::llround(cl->number)) : kNoId;
      const std::vector<ObjectId> v = takesOf(s, ch);
      if (std::find(v.begin(), v.end(), clip) == v.end()) return failR("give clip: one of the Scribe's recorded takes (op takes lists them)");
      if (!loadTake(d, ch, clip)) return failR("could not load the take");
    }
    ObjectId cur = kNoId;
    Json list = Json::makeArray();
    for (ObjectId id : takesOf(d.song(), ch, &cur)) {
      const Clip* k = d.song().clip(id);
      list.array.push_back(obj({{"clip", Json::makeNumber(id)}, {"take", Json::makeNumber(k ? k->take + 1 : 0)}, {"current", boolJ(id == cur)}}));
    }
    return okR(obj({{"takes", list}}), op == "takes" ? "the recorded takes" : "loaded the take");
  }
  return failR("unknown op " + op);
}

}  // namespace gl::packs::scribe::take
