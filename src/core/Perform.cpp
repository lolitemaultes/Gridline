// Gridline - K-100: the Pads view's performance model (see Perform.h).
#include "Perform.h"
#include <algorithm>
#include <cmath>
#include "ClipLock.h"
#include "Document.h"
#include "MenuParity.h"
#include "TrackModes.h"

namespace gl::perform {

const char* xfadeCurveName(int curve) {
  switch (curve) {
    case 1: return "Sharp cut";
    case 2: return "Linear";
    default: return "Smooth";
  }
}

const char* sideName(int side) { return side == 1 ? "A" : side == 2 ? "B" : ""; }

float xfadeGain(float pos, int curve, int side) {
  if (side != 1 && side != 2) return 1.0f;
  float x = pos < 0.0f ? 0.0f : pos > 1.0f ? 1.0f : pos;
  if (side == 1) x = 1.0f - x;  // how far towards this side the fader is (1: all the way)
  switch (curve) {
    case 1:  // sharp cut: full until the last 5 % towards the other side
      return x >= 0.05f ? 1.0f : x / 0.05f;
    case 2: return x;
    default: return std::sin(x * 1.57079632679f);  // equal power
  }
}

std::string macroName(const Song& s, int k) {
  if (k >= 0 && k < kPerfMacros && !s.perform.macros[static_cast<size_t>(k)].name.empty()) return s.perform.macros[static_cast<size_t>(k)].name;
  return "Macro " + std::to_string(k + 1);
}

std::vector<const ModLink*> macroLinks(const Song& s, int k) {
  std::vector<const ModLink*> out;
  for (const auto& l : s.modLinks)
    if (l.sourceOwner == kSongId && l.sourceSlot == kLayerMacroSlot && l.sourceOutput == k) out.push_back(&l);
  return out;
}

// ---- loop layers ------------------------------------------------------------------------------

bool layerAudible(const Clip& c, size_t i) {
  if (i >= c.layers.size() || c.layers[i].muted) return false;
  bool anySolo = false;
  for (const ClipLayer& l : c.layers) anySolo = anySolo || l.solo;
  return !anySolo || c.layers[i].solo;
}

int audibleLayers(const Clip& c) {
  int n = 0;
  for (size_t i = 0; i < c.layers.size(); ++i) n += layerAudible(c, i) ? 1 : 0;
  return n;
}

int nextPass(const Clip& c) {
  int p = 0;
  for (const ClipLayer& l : c.layers) p = std::max(p, l.pass);
  return p + 1;
}

bool layersFull(const Clip& c) { return static_cast<int>(c.layers.size()) >= kMaxClipLayers; }

std::string layerLabel(const Clip& c, size_t i) {
  // L1 is the clip's own content; layer i is L(i + 2), its pass number when none was removed.
  const int pass = i < c.layers.size() ? c.layers[i].pass : static_cast<int>(i) + 1;
  return "L" + std::to_string(pass + 1);
}

namespace {
bool usedBy(const std::vector<Clip>& pl, ObjectId source, ObjectId clip, int layerIndex) {
  for (const Clip& c : pl) {
    if (c.id != clip && (c.pattern == source || (c.kind != ClipKind::Pattern && c.source == source))) return true;
    for (size_t i = 0; i < c.layers.size(); ++i)
      if (c.layers[i].source == source && !(c.id == clip && static_cast<int>(i) == layerIndex)) return true;
  }
  return false;
}
// Removes a layer's pattern or channel when nothing refers to it any more.
void dropSource(Song& s, ObjectId src) {
  if (src == kNoId) return;
  bool used = usedBy(s.playlist, src, kNoId, -1);
  for (const Arrangement& ar : s.arrangements) used = used || usedBy(ar.playlist, src, kNoId, -1);
  if (used) return;
  s.patterns.erase(std::remove_if(s.patterns.begin(), s.patterns.end(), [src](const Pattern& p) { return p.id == src; }), s.patterns.end());
  const bool chan = std::any_of(s.channels.begin(), s.channels.end(), [src](const Channel& c) { return c.id == src; });
  if (chan) {
    s.channels.erase(std::remove_if(s.channels.begin(), s.channels.end(), [src](const Channel& c) { return c.id == src; }), s.channels.end());
    for (Pattern& p : s.patterns) p.notes.erase(src), p.steps.erase(src), p.stepProps.erase(src), p.stepLoop.erase(src), p.lanes.erase(src);
  }
}
}  // namespace

bool sourceUsedElsewhere(const Song& s, ObjectId source, ObjectId clip, int layerIndex) {
  if (usedBy(s.playlist, source, clip, layerIndex)) return true;
  for (const Arrangement& ar : s.arrangements)
    if (usedBy(ar.playlist, source, clip, layerIndex)) return true;
  return false;
}

ObjectId addLayerPattern(Song& s, const Clip& base, const std::map<ObjectId, std::vector<Note>>& notes) {
  const Pattern* bp = base.kind == ClipKind::Pattern ? s.pattern(base.pattern) : nullptr;
  if (!bp) return kNoId;
  Pattern p;
  p.id = s.allocateId();
  p.name = (bp->name.empty() ? std::string("Clip") : bp->name) + " L" + std::to_string(nextPass(base) + 1);
  p.color = bp->color;
  p.stepsPerBar = bp->stepsPerBar;
  p.meterNum = bp->meterNum, p.meterDen = bp->meterDen;
  const Tick bar = std::max<Tick>(1, s.patternBarTicks(*bp));
  p.bars = static_cast<int>(std::clamp<Tick>((s.clipLength(base) + bar - 1) / bar, 1, kMaxPatternBars));
  for (const auto& [ch, ns] : notes)
    if (!ns.empty()) p.notes[ch] = ns;
  s.patterns.push_back(std::move(p));
  return s.patterns.back().id;
}

bool appendLayer(Song& s, ObjectId clip, const ClipLayer& layer) {
  Clip* c = s.clip(clip);
  if (!c || layersFull(*c)) return false;
  ClipLayer l = layer;
  if (l.pass <= 0) l.pass = nextPass(*c);
  l.gain = std::clamp(l.gain, 0.0f, 2.0f);
  c->layers.push_back(l);
  return true;
}

bool removeLayer(Song& s, ObjectId clip, size_t i) {
  Clip* c = s.clip(clip);
  if (!c || i >= c->layers.size()) return false;
  const ObjectId src = c->layers[i].source;
  c->layers.erase(c->layers.begin() + static_cast<std::ptrdiff_t>(i));
  dropSource(s, src);
  return true;
}

bool mergeMidiLayers(Song& s, ObjectId clip) {
  Clip* c = s.clip(clip);
  if (!c || c->kind != ClipKind::Pattern || c->layers.empty() || !s.pattern(c->pattern)) return false;
  // The notes the stack plays, in the clip's content ticks.
  std::map<ObjectId, std::vector<Note>> add;
  for (size_t i = 0; i < c->layers.size(); ++i) {
    if (!layerAudible(*c, i)) continue;
    const Pattern* lp = s.pattern(c->layers[i].source);
    if (!lp) continue;
    const float g = c->layers[i].gain;
    for (const auto& [ch, ns] : lp->notes)
      for (Note n : ns) {
        n.velocity = std::clamp(static_cast<int>(std::lround(static_cast<float>(n.velocity) * g)), 1, 127);
        add[ch].push_back(n);
      }
  }
  // A pattern other clips play is copied for this clip first, so they keep sounding as before.
  ObjectId pid = c->pattern;
  bool shared = false;
  for (const Clip& o : s.playlist) shared = shared || (o.id != c->id && o.kind == ClipKind::Pattern && o.pattern == pid);
  for (const Arrangement& ar : s.arrangements)
    for (const Clip& o : ar.playlist) shared = shared || (o.kind == ClipKind::Pattern && o.pattern == pid && o.id != c->id);
  if (shared) {
    Pattern copy = *s.pattern(pid);
    copy.id = s.allocateId();
    copy.name += " (merged)";
    s.patterns.push_back(std::move(copy));
    pid = s.patterns.back().id;
    c = s.clip(clip);
    c->pattern = pid;
  }
  Pattern* p = s.pattern(pid);
  const Tick clipLen = std::max<Tick>(1, s.clipLength(*c));
  const Tick patLen = std::max<Tick>(1, s.patternContentLength(*p));
  // A clip that loops a shorter pattern: the pattern is written out to the clip's length first.
  if (c->loop && patLen < clipLen) {
    for (auto& [ch, ns] : p->notes) {
      const std::vector<Note> one = ns;
      for (Tick at = patLen; at < clipLen; at += patLen)
        for (Note n : one) {
          n.start += at;
          if (n.start < clipLen) ns.push_back(n);
        }
    }
    const Tick bar = std::max<Tick>(1, s.patternBarTicks(*p));
    p->bars = std::max(p->bars, static_cast<int>(std::min<Tick>((clipLen + bar - 1) / bar, kMaxPatternBars)));
  }
  for (auto& [ch, ns] : add) {
    auto& dst = p->notes[ch];
    for (Note n : ns) {
      n.start += c->offset;  // content ticks of the clip are pattern ticks after its offset
      dst.push_back(n);
    }
    std::stable_sort(dst.begin(), dst.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
  }
  std::vector<ObjectId> srcs;
  for (const ClipLayer& l : c->layers) srcs.push_back(l.source);
  c->layers.clear();
  for (ObjectId src : srcs) dropSource(s, src);
  return true;
}

bool addMidiLayer(Document& d, ObjectId clip, const std::map<ObjectId, std::vector<Note>>& notes) {
  const Clip* c = d.song().clip(clip);
  if (!c || c->kind != ClipKind::Pattern || layersFull(*c)) return false;
  bool any = false;
  for (const auto& [ch, ns] : notes) any = any || !ns.empty();
  if (!any) return false;
  bool ok = false;
  d.editSong("record layer", [&](Song& s) {
    const Clip* base = s.clip(clip);
    if (!base) return;
    const ObjectId pid = addLayerPattern(s, *base, notes);
    ClipLayer l;
    l.source = pid;
    l.pass = 0;  // (numbered after the clip's newest)
    ok = pid != kNoId && appendLayer(s, clip, l);
  });
  return ok;
}

ObjectId layerAsClip(Document& d, ObjectId clip, const std::map<ObjectId, std::vector<Note>>& notes) {
  const Clip* c = d.song().clip(clip);
  bool any = false;
  for (const auto& [ch, ns] : notes) any = any || !ns.empty();
  if (!c || c->kind != ClipKind::Pattern || !any) return kNoId;
  const Tick a = c->start, len = std::max<Tick>(1, d.song().clipLength(*c));
  const int to = cliplock::freeTrack(d.song(), c->track, a, a + len);
  if (to < 0) return kNoId;
  ObjectId made = kNoId;
  d.editSong("record layer", [&](Song& s) {
    const Clip* base = s.clip(clip);
    const ObjectId pid = base ? addLayerPattern(s, *base, notes) : kNoId;
    if (pid == kNoId) return;
    if (static_cast<int>(s.tracks.size()) <= to) s.tracks.resize(static_cast<size_t>(to) + 1);
    Clip n;
    n.id = made = s.allocateId();
    n.pattern = pid, n.track = to, n.start = a, n.length = len;
    s.playlist.push_back(n);
  });
  return made;
}

long passesEnded(double last, double played, double now, double len) {
  if (!(len > 0)) return 0;
  return std::max(0L, std::lround((last + std::max(0.0, played) - now) / len));
}

ObjectId recordPass(Document& d, ObjectId clip, ObjectId into, const std::map<ObjectId, std::vector<Note>>& notes) {
  const Song& s = d.song();
  if (!cliplock::locked(s, clip)) return addMidiLayer(d, clip, notes) ? clip : kNoId;
  if (s.clip(into) && !cliplock::locked(s, into)) return addMidiLayer(d, into, notes) ? into : kNoId;
  return layerAsClip(d, clip, notes);
}

bool undoLayer(Document& d, ObjectId clip) {
  const Clip* c = d.song().clip(clip);
  if (!c || c->layers.empty()) return false;
  const size_t i = c->layers.size() - 1;
  d.editSong("undo layer", [&](Song& s) { removeLayer(s, clip, i); });
  return true;
}

bool clearLayers(Document& d, ObjectId clip) {
  const Clip* c = d.song().clip(clip);
  if (!c || c->layers.empty()) return false;
  d.editSong("clear layers", [&](Song& s) {
    while (const Clip* x = s.clip(clip)) {
      if (x->layers.empty() || !removeLayer(s, clip, x->layers.size() - 1)) break;
    }
  });
  return true;
}

bool setLayerMuted(Document& d, ObjectId clip, size_t i, bool muted) {
  const Clip* c = d.song().clip(clip);
  if (!c || i >= c->layers.size() || c->layers[i].muted == muted) return false;
  return d.editClip(clip, muted ? "mute layer" : "unmute layer", [i, muted](Clip& x) { x.layers[i].muted = muted; });
}

bool setLayerSolo(Document& d, ObjectId clip, size_t i, bool solo) {
  const Clip* c = d.song().clip(clip);
  if (!c || i >= c->layers.size() || c->layers[i].solo == solo) return false;
  return d.editClip(clip, solo ? "solo layer" : "unsolo layer", [i, solo](Clip& x) { x.layers[i].solo = solo; });
}

bool setLayerGain(Document& d, ObjectId clip, size_t i, float gain) {
  const Clip* c = d.song().clip(clip);
  gain = std::clamp(gain, 0.0f, 2.0f);
  if (!c || i >= c->layers.size() || c->layers[i].gain == gain) return false;
  const uint64_t key = (uint64_t{0x4B100} << 40) ^ (static_cast<uint64_t>(clip) << 8) ^ static_cast<uint64_t>(i);
  return d.editClip(clip, "layer gain", [i, gain](Clip& x) { x.layers[i].gain = gain; }, key);
}

bool mergeMidi(Document& d, ObjectId clip) {
  const Clip* c = d.song().clip(clip);
  if (!c || c->kind != ClipKind::Pattern || c->layers.empty()) return false;
  bool ok = false;
  d.editSong("merge layers", [&](Song& s) { ok = mergeMidiLayers(s, clip); });
  return ok;
}

// ---- crossfader and macro edits -------------------------------------------------------------

bool setTrackSide(Document& d, int track, int side) {
  const Song& s = d.song();
  side = std::clamp(side, 0, 2);
  if (track < 0 || track >= static_cast<int>(s.tracks.size()) || s.tracks[static_cast<size_t>(track)].xfade == side) return false;
  return d.editPlaylistTrack(track, "crossfader side", [side](PlaylistTrack& t) { t.xfade = static_cast<uint8_t>(side); });
}

bool setXfadeCurve(Document& d, int curve) {
  curve = std::clamp(curve, 0, kXfadeCurves - 1);
  if (d.song().perform.xfadeCurve == curve) return false;
  d.editSong("crossfader curve", [curve](Song& s) { s.perform.xfadeCurve = static_cast<uint8_t>(curve); });
  return true;
}

bool renameMacro(Document& d, int k, const std::string& name) {
  if (k < 0 || k >= kPerfMacros) return false;
  const std::string n = name.substr(0, 24);
  if (d.song().perform.macros[static_cast<size_t>(k)].name == n) return false;
  d.editSong("rename macro", [k, n](Song& s) { s.perform.macros[static_cast<size_t>(k)].name = n; });
  return true;
}

// ---- the clip grid ----------------------------------------------------------------------------

int makeClipGrid(Document& d) {
  const Tick st = trackmodes::sceneTicksOf(d.song());
  if (ops::prepareClipGrid(d, st) > 0) return trackmodes::sceneCount(d.song());
  if (d.song().live.areaEnd > 0) return 0;
  // Nothing to place: an empty grid of four scenes to drop clips into or record into.
  ops::extendLiveArea(d, st * 4);
  return trackmodes::sceneCount(d.song());
}

bool removeClipGrid(Document& d) {
  const Tick area = d.song().live.areaEnd;
  if (area <= 0) return false;
  // A grid made since K-489 (gridOnly) moved the loop range, Project End and chord lane with the song; a 0.7.9
  // grid and Studio's own live area moved only the clips and markers, so only those move back.
  const bool movedMarks = d.song().live.gridOnly;
  d.editSong("remove the clip grid", [area, movedMarks](Song& x) {
    x.playlist.erase(std::remove_if(x.playlist.begin(), x.playlist.end(), [area](const Clip& c) { return c.start < area; }), x.playlist.end());
    for (Clip& c : x.playlist) c.start -= area;
    for (Marker& m : x.markers)
      if (m.pos >= area) m.pos -= area;
    std::stable_sort(x.markers.begin(), x.markers.end(), [](const Marker& p, const Marker& q) { return p.pos < q.pos; });
    if (movedMarks) trackmodes::shiftAfterArea(x, area, -area);
    for (PlaylistTrack& t : x.tracks) t.noStop.clear();
    x.live.areaEnd = 0;
    x.live.sceneLen = 0;
    x.live.scenes.clear();
    x.live.gridOnly = false;
  });
  return true;
}

}  // namespace gl::perform
