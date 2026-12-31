// Gridline: playlist clips rendered to audio one at a time (K-250, K-251). See ClipRender.h.
#include "ClipRender.h"
#include <algorithm>
#include <filesystem>
#include <map>
#include "../core/PluginInfo.h"
#include "../core/TrackReceipt.h"
#include "../packs/edison/edison.h"
#include "ClipOps.h"
#include "Export.h"
#include "ProvenanceRender.h"
#include "Sample.h"

namespace fs = std::filesystem;

namespace gl {

namespace ed = packs::edison;

Song clipAloneSong(const Song& song, ObjectId clip) {
  Song s = stemSong(song, song.masterId(), false);  // every mixer track as it is, the master neutral
  s.playlist.erase(std::remove_if(s.playlist.begin(), s.playlist.end(), [&](const Clip& x) { return x.id != clip && x.kind != ClipKind::Automation; }),
                   s.playlist.end());
  for (auto& t : s.tracks) t.muted = false;
  for (auto& x : s.playlist)
    if (x.id == clip) x.muted = false;
  s.live.areaEnd = 0;  // the arrangement only
  return s;
}

RenderResult renderClipAlone(const Song& song, ObjectId clip, int sampleRate, std::function<void(double)> progress,
                             const std::atomic<bool>* cancel, const tap::Pass* tapPass) {
  RenderResult none;
  const Clip* k = song.clip(clip);
  if (!k || k->kind == ClipKind::Automation) {
    none.error = "no clip to render";
    return none;
  }
  const Tick len = song.clipLength(*k);
  if (len <= 0) {
    none.error = "the clip is empty";
    return none;
  }
  RenderJob j;
  j.sampleRate = sampleRate;
  j.scope = RenderScope::Range;
  j.start = k->start;
  j.end = k->start + len;
  j.tail = TailMode::Cut;
  j.arrangementOnly = true;
  j.progress = std::move(progress);
  j.cancel = cancel;
  j.tapPass = tapPass;
  return renderAudio(clipAloneSong(song, clip), j);
}

RenderResult renderClipAloneTraced(const Song& song, ObjectId clip, int sampleRate, receipt::OriginV2& origin,
                                   std::function<void(double)> progress, const std::atomic<bool>* cancel) {
  origin = receipt::OriginV2{};
  const Song alone = song.clip(clip) ? clipAloneSong(song, clip) : song;
  const prov::Recorder rec(alone);
  RenderResult r = renderClipAlone(song, clip, sampleRate, std::move(progress), cancel, rec.pass());
  if (r.error.empty() && !r.cancelled) origin = rec.origin(static_cast<double>(r.audio.frames) / std::max(1, r.sampleRate), 0.0, "clip");
  return r;
}

std::vector<ObjectId> renderableClips(const Song& song, const std::set<ObjectId>& clips) {
  std::vector<const Clip*> v;
  for (const auto& c : song.playlist)
    if (clips.count(c.id) && c.kind != ClipKind::Automation) v.push_back(&c);
  std::stable_sort(v.begin(), v.end(), [](const Clip* a, const Clip* b) { return a->start != b->start ? a->start < b->start : a->track < b->track; });
  std::vector<ObjectId> out;
  out.reserve(v.size());
  for (const Clip* c : v) out.push_back(c->id);
  return out;
}

std::string clipRenderName(const Song& song, ObjectId clip) {
  const Clip* c = song.clip(clip);
  if (!c) return "Clip";
  if (c->kind == ClipKind::Audio)
    if (const Channel* ch = song.channel(c->source); ch && !ch->name.empty()) return ch->name;
  if (c->kind == ClipKind::Pattern)
    if (const Pattern* p = song.pattern(c->pattern); p && !p->name.empty()) return p->name;
  return "Clip";
}

std::vector<std::string> batchFileNames(const Song& song, const std::vector<ObjectId>& clips, const std::set<std::string>& taken) {
  std::set<std::string> used = taken;
  std::vector<std::string> out;
  out.reserve(clips.size());
  for (ObjectId id : clips) {
    const std::string base = cleanFileName(clipRenderName(song, id));
    std::string n = base;
    for (int k = 2; used.count(n); ++k) n = base + " " + std::to_string(k);
    used.insert(n);
    out.push_back(n);
  }
  return out;
}

bool clipRenderOrigin(const Song& song, ObjectId clip, int64_t frames, int sampleRate, receipt::Origin& og) {
  const Clip* k = song.clip(clip);
  if (!k) return false;
  og = receipt::Origin{};
  if (k->kind == ClipKind::Audio) {  // J-219: the clip's part of its file
    const Channel* ch = song.channel(k->source);
    if (!ch || frames <= 0) return false;
    og.source = ch->plugin.data.substr(0, ch->plugin.data.find('\n'));
    if (og.source.empty()) return false;
    og.start = std::max(0.0, k->audioStart);
    og.end = k->audioEnd > og.start ? k->audioEnd : -1;
    if (og.end < 0)
      if (SamplePtr sp = sampleCache().get(og.source)) og.end = sp->seconds();
    if (og.end > 0) og.speed = (og.end - og.start) / (static_cast<double>(frames) / sampleRate);
    else og.rangeKnown = false;
    og.reverse = k->reverse;
    og.kind = "clip";
    return true;
  }
  // A pattern clip: the files its instruments read (which parts is not known).
  og.rangeKnown = false;
  og.kind = "render";
  std::set<std::string> seen;
  std::vector<ObjectId> chans;
  if (const Pattern* p = song.pattern(k->pattern)) {
    for (const auto& [id, st] : p->steps) chans.push_back(id);
    for (const auto& [id, n] : p->notes) chans.push_back(id);
  }
  for (ObjectId id : chans)
    if (const Channel* ch = song.channel(id); ch && !ch->plugin.data.empty() && ch->plugin.data.front() == '/' && seen.insert(ch->plugin.data).second)
      og.sources.push_back(ch->plugin.data);
  if (og.sources.empty()) return false;
  og.source = og.sources.front();
  return true;
}

namespace {

ed::Audio toAudio(const AudioBuffer& b, int rate) {
  ed::Audio a = ed::makeAudio(rate, 2, static_cast<int64_t>(b.frames));
  if (b.channels == 0) return a;
  std::copy(b.plane(0), b.plane(0) + b.frames, a.L.begin());
  const float* r = b.plane(b.channels > 1 ? 1 : 0);
  std::copy(r, r + b.frames, a.R.begin());
  return a;
}

// One clip's render written into `dir` (32-bit float, named after the clip and its audio), with
// its trail (K-321 c: `origin`, also written as its sidecar).
std::string writeRender(const Song& song, ObjectId clip, const std::string& dir, int rate, receipt::OriginV2& og, std::string* err = nullptr,
                        std::function<void(double)> progress = {}, const std::atomic<bool>* cancel = nullptr) {
  RenderResult r = renderClipAloneTraced(song, clip, rate, og, std::move(progress), cancel);
  if (err && err->empty()) *err = r.error;
  if (!r.error.empty() || r.cancelled || r.audio.frames == 0) return std::string();
  const ed::Audio au = toAudio(r.audio, rate);
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  const std::string path = ed::renderPath(dir, cleanFileName(clipRenderName(song, clip) + " rendered"), ed::audioHash(au));
  if (!ed::writeWavFile(path, ed::makeContent(au), 32)) return std::string();  // origin: prov
  prov::write(path, og);
  return path;
}

}  // namespace

ObjectId renderClipInPlace(Song& song, ObjectId clip, const std::string& dir, int sampleRate) {
  const Clip* k = song.clip(clip);
  if (!k || k->kind == ClipKind::Automation) return kNoId;
  const Clip old = *k;
  const Tick len = song.clipLength(old);
  const std::string name = clipRenderName(song, clip);
  receipt::OriginV2 og;
  const std::string path = writeRender(song, clip, dir, sampleRate, og);
  if (path.empty()) return kNoId;
  prov::remember(song, path, og);  // K-321 c: the project keeps the trail (same edit)
  Channel ch;
  ch.id = song.allocateId();
  ch.name = name + " (rendered)";
  ch.color = 0x8A9BA8;
  ch.plugin = defaultPluginState("gl.sampler");
  ch.plugin.data = path;
  ch.mixerTrack = song.masterId();  // its mixer track's effects are in the render
  song.channels.push_back(ch);
  song.playlist.erase(std::remove_if(song.playlist.begin(), song.playlist.end(), [&](const Clip& c) { return c.id == clip; }), song.playlist.end());
  Clip c;
  c.id = song.allocateId();
  c.kind = ClipKind::Audio;
  c.source = ch.id;
  c.track = std::max(0, old.track);
  c.start = old.start;
  c.length = len;
  c.muted = old.muted;
  c.group = old.group;
  song.playlist.push_back(c);
  return c.id;
}

std::vector<ClipRendered> renderClipsForPlace(const Song& song, const std::set<ObjectId>& clips, const std::string& dir, int sampleRate, std::string* err,
                                              std::function<void(double)> progress, const std::atomic<bool>* cancel) {
  std::vector<ClipRendered> out;
  const std::vector<ObjectId> ids = renderableClips(song, clips);
  const double n = static_cast<double>(std::max<size_t>(1, ids.size()));
  for (size_t i = 0; i < ids.size(); ++i) {
    if (cancel && cancel->load()) break;
    const double base = static_cast<double>(i) / n;
    auto og = std::make_shared<receipt::OriginV2>();
    std::string path = writeRender(song, ids[i], dir, sampleRate, *og, err, progress ? [&progress, base, n](double p) { progress(base + p / n); } : std::function<void(double)>{}, cancel);
    if (path.empty()) continue;
    const Clip& was = *song.clip(ids[i]);
    out.push_back({was, song.clipLength(was), clipRenderName(song, ids[i]), std::move(path), std::move(og)});
  }
  return out;
}

std::vector<ObjectId> placeClipRenders(Song& song, const std::vector<ClipRendered>& renders) {
  std::vector<ObjectId> out;
  for (const ClipRendered& r : renders) {
    prov::remember(song, r.path, *r.origin);  // K-321 c: the project keeps the trail (same edit)
    if (!song.clip(r.was.id)) continue;
    Channel ch;
    ch.id = song.allocateId();
    ch.name = r.name + " (rendered)";
    ch.color = 0x8A9BA8;
    ch.plugin = defaultPluginState("gl.sampler");
    ch.plugin.data = r.path;
    ch.mixerTrack = song.masterId();  // its mixer track's effects are in the render
    song.channels.push_back(ch);
    song.playlist.erase(std::remove_if(song.playlist.begin(), song.playlist.end(), [&](const Clip& c) { return c.id == r.was.id; }), song.playlist.end());
    Clip c;
    c.id = song.allocateId();
    c.kind = ClipKind::Audio;
    c.source = ch.id;
    c.track = std::max(0, r.was.track);
    c.start = r.was.start;
    c.length = r.length;
    c.muted = r.was.muted;
    c.group = r.was.group;
    song.playlist.push_back(c);
    out.push_back(c.id);
  }
  return out;
}

std::vector<ObjectId> renderClipsInPlace(Song& song, const std::set<ObjectId>& clips, const std::string& dir, int sampleRate) {
  // Every render reads the song as it was (a clip rendered first never sounds in the next one's render).
  return placeClipRenders(song, renderClipsForPlace(song, clips, dir, sampleRate));
}

std::vector<ClipFile> renderClipsToFiles(const Song& song, const std::set<ObjectId>& clips, const std::string& dir, int sampleRate, int bits,
                                         std::string* err, std::function<void(double)> progress, const std::atomic<bool>* cancel) {
  std::vector<ClipFile> out;
  const std::vector<ObjectId> ids = renderableClips(song, clips);
  if (ids.empty()) {
    if (err) *err = "no clips to render";
    return out;
  }
  std::error_code ec;
  fs::create_directories(fs::u8path(dir), ec);
  std::set<std::string> taken;  // the folder's own WAV files are never overwritten
  for (const auto& e : fs::directory_iterator(fs::u8path(dir), ec))
    if (e.path().extension() == ".wav") taken.insert(e.path().stem().u8string());
  const std::vector<std::string> names = batchFileNames(song, ids, taken);
  const double n = static_cast<double>(ids.size());
  for (size_t i = 0; i < ids.size(); ++i) {
    if (cancel && cancel->load()) break;
    const double base = static_cast<double>(i) / n;
    receipt::OriginV2 og;
    RenderResult r = renderClipAloneTraced(song, ids[i], sampleRate, og, progress ? [&progress, base, n](double p) { progress(base + p / n); } : std::function<void(double)>{}, cancel);
    if (r.cancelled || (cancel && cancel->load())) break;
    if (!r.error.empty() || r.audio.frames == 0) {
      if (err && err->empty()) *err = r.error.empty() ? std::string("nothing to render") : r.error;
      continue;
    }
    const std::string path = (fs::u8path(dir) / fs::u8path(names[i] + ".wav")).u8string();
    AudioFileOptions o;
    o.bits = bits;
    o.cancel = cancel;
    std::string e;
    if (!writeAudioFile(path, r.audio, sampleRate, o, &e)) {  // origin: prov
      if (err && err->empty()) *err = e;
      continue;
    }
    prov::write(path, og);
    out.push_back({ids[i], path});
  }
  if (progress) progress(1.0);
  return out;
}

}  // namespace gl
