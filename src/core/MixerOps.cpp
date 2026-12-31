// Gridline — mixer track operations (J-12). See MixerOps.h.
#include "MixerOps.h"
#include "SurroundOps.h"
#include "EffectSlots.h"
#include "TrackOrder.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include "I18n.h"
#include "Json.h"
#include "Params.h"
#include "PluginParams.h"
#include "Project.h"
#include "StageRoomOps.h"
#include "TrackIconSet.h"
#include "ClampSafe.h"
#include "../packs/modulation/braid.h"

namespace gl::mixops {

namespace {

std::string trackLabel(const Song& s, ObjectId id) {
  int i = s.mixerIndex(id);
  return i < 0 ? std::string("?") : mixerTrackName(s, static_cast<size_t>(i));
}

const Send* findSend(const MixerTrack& t, ObjectId to) {
  for (const auto& sd : t.sends)
    if (sd.to == to) return &sd;
  return nullptr;
}

// Applies `fn` to each listed track as one undo step; true if any changed.
bool editEach(Document& d, const std::vector<ObjectId>& tracks, const std::string& label,
              const std::function<void(MixerTrack&)>& fn) {
  bool any = false;
  d.beginGroup(label);
  for (ObjectId id : tracks) {
    const MixerTrack* t = d.song().mixerTrack(id);
    if (!t) continue;
    MixerTrack copy = *t;
    fn(copy);
    if (copy == *t) continue;
    any |= d.editMixerTrack(id, label, fn);
  }
  d.endGroup();
  return any;
}

Rgb lerpRgb(Rgb a, Rgb b, double t) {
  auto ch = [&](int sh) {
    double x = ((a >> sh) & 0xFF) + (static_cast<double>((b >> sh) & 0xFF) - ((a >> sh) & 0xFF)) * t;
    return static_cast<Rgb>(std::clamp(static_cast<int>(std::lround(x)), 0, 255)) << sh;
  };
  return ch(16) | ch(8) | ch(0);
}

// True when (owner, index) addresses a parameter of slot `slot` on `track`
// (including its mix and enable switches).
bool slotParamOf(ObjectId owner, uint32_t index, ObjectId track, int& slot) {
  if (owner != track || index < kSlotBase) return false;
  slot = static_cast<int>((index - kSlotBase) / kSlotStride);
  return fxslots::validSlot(slot);
}

}  // namespace

// ---------------------------------------------------------------- routing ----

std::vector<ObjectId> cyclePath(const Song& s, ObjectId from, ObjectId to) {
  if (!s.mixerTrack(from) || !s.mixerTrack(to)) return {};
  if (from == to) return {from};
  // Depth-first search for a route chain to → … → from.
  std::vector<ObjectId> path;
  std::set<ObjectId> seen;
  std::function<bool(ObjectId)> dfs = [&](ObjectId x) {
    path.push_back(x);
    if (x == from) return true;
    if (seen.insert(x).second)
      if (const MixerTrack* t = s.mixerTrack(x))
        for (const auto& sd : t->sends)
          if (dfs(sd.to)) return true;
    path.pop_back();
    return false;
  };
  return dfs(to) ? path : std::vector<ObjectId>{};
}

std::string routeProblem(const Song& s, ObjectId from, ObjectId to) {
  if (!s.mixerTrack(from) || !s.mixerTrack(to)) return "That track no longer exists";
  if (from == to) return "A track can't route into itself";
  if (from == s.masterId()) return "The master feeds the audio output only";
  if (const MixerTrack* t = s.mixerTrack(from); t && findSend(*t, to)) return "";
  std::vector<ObjectId> loop = cyclePath(s, from, to);
  if (loop.empty()) return "";
  std::string msg = "Routing " + trackLabel(s, from) + " to " + trackLabel(s, to) + " would make a feedback loop: ";
  msg += trackLabel(s, from);
  for (ObjectId id : loop) msg += " \xE2\x86\x92 " + trackLabel(s, id);
  return msg;
}

int route(Document& d, const std::vector<ObjectId>& from, const std::vector<ObjectId>& to, RouteMode mode, std::string* err) {
  static const char* labels[] = {"route mixer tracks", "route mixer tracks only", "sidechain mixer tracks",
                                 "sidechain mixer tracks only"};
  const char* label = labels[static_cast<int>(mode)];
  int made = 0;
  bool reported = false;
  d.beginGroup(label);
  for (ObjectId f : from)
    for (ObjectId t : to) {
      if (f == t) continue;
      std::string why = routeProblem(d.song(), f, t);
      if (!why.empty()) {
        if (err && !reported) *err = why;
        reported = true;
        continue;
      }
      const bool sc = mode == RouteMode::Sidechain || mode == RouteMode::SidechainOnly;
      auto inCall = [&](ObjectId x) { return std::find(to.begin(), to.end(), x) != to.end(); };
      const bool ok = d.editMixerTrack(f, label, [&](MixerTrack& m) {
        // "Only" keeps nothing but the destinations of this call (so several
        // destinations can be routed "only" together); "sidechain only" does
        // the same for the sidechain routes.
        m.sends.erase(std::remove_if(m.sends.begin(), m.sends.end(),
                                     [&](const Send& x) {
                                       if (inCall(x.to)) return false;
                                       return mode == RouteMode::Only || (mode == RouteMode::SidechainOnly && x.sidechain);
                                     }),
                      m.sends.end());
        auto it = std::find_if(m.sends.begin(), m.sends.end(), [&](const Send& x) { return x.to == t; });
        if (it == m.sends.end())
          m.sends.push_back({t, 1.0f, sc, false});
        else
          it->sidechain = sc;
      });
      made += ok ? 1 : 0;
    }
  d.endGroup();
  return made;
}

ObjectId createSubmix(Document& d, const std::vector<ObjectId>& tracks, const std::string& name) {
  const Song& s = d.song();
  int last = 0;
  for (ObjectId id : tracks) last = std::max(last, s.mixerIndex(id));
  if (last < 1 || static_cast<int>(s.mixer.size()) > kMaxMixerInserts) return kNoId;
  d.beginGroup("create submix");
  ObjectId sub = insertTracks(d, last + 1, 1).front();
  d.editMixerTrack(sub, "create submix", [&](MixerTrack& m) { m.name = name; });
  std::vector<ObjectId> srcs;
  for (ObjectId id : tracks)
    if (id != d.song().masterId() && d.song().mixerTrack(id)) srcs.push_back(id);
  int n = route(d, srcs, {sub}, RouteMode::Only);
  d.endGroup();
  if (n == 0) {
    d.undo();
    return kNoId;
  }
  return sub;
}

int resetRouting(Document& d, const std::vector<ObjectId>& tracks) {
  const ObjectId m = d.song().masterId();
  int n = 0;
  d.beginGroup("reset mixer routing");
  for (ObjectId id : tracks) {
    const MixerTrack* t = d.song().mixerTrack(id);
    if (!t || id == m) continue;
    if (t->sends.size() == 1 && t->sends[0].to == m && !t->sends[0].sidechain && !t->sends[0].preFader &&
        t->sends[0].level == 1.0f)
      continue;
    n += d.editMixerTrack(id, "reset mixer routing", [&](MixerTrack& x) { x.sends = {{m, 1.0f, false, false}}; }) ? 1 : 0;
  }
  d.endGroup();
  return n;
}

int unrouteIncoming(Document& d, ObjectId dest) {
  const ObjectId m = d.song().masterId();
  if (dest == m || !d.song().mixerTrack(dest)) return 0;  // the master's inputs are never unrouted
  std::vector<ObjectId> srcs = routedTo(d.song(), dest);
  int n = 0;
  d.beginGroup("unroute tracks");
  for (ObjectId id : srcs)
    n += d.editMixerTrack(id, "unroute tracks", [&](MixerTrack& x) {
      x.sends.erase(std::remove_if(x.sends.begin(), x.sends.end(), [&](const Send& sd) { return sd.to == dest; }), x.sends.end());
      if (x.sends.empty() && dest != m) x.sends.push_back({m, 1.0f, false, false});
    }) ? 1 : 0;
  d.endGroup();
  return n;
}

bool setSendPreFader(Document& d, ObjectId from, ObjectId to, bool pre) {
  const MixerTrack* t = d.song().mixerTrack(from);
  const Send* sd = t ? findSend(*t, to) : nullptr;
  if (!sd || sd->preFader == pre) return false;
  return d.editMixerTrack(from, pre ? "pre-fader send" : "post-fader send", [&](MixerTrack& m) {
    for (auto& x : m.sends)
      if (x.to == to) x.preFader = pre;
  });
}

bool setSendRoom(Document& d, ObjectId from, ObjectId to, bool on) {
  const MixerTrack* t = d.song().mixerTrack(from);
  const Send* sd = t ? findSend(*t, to) : nullptr;
  if (!sd || sd->sidechain || sd->stageRoom == on) return false;
  return d.editMixerTrack(from, on ? "room send" : "plain send", [&](MixerTrack& m) {
    for (auto& x : m.sends)
      if (x.to == to) x.stageRoom = on;
  });
}

const MixerTrack* stageRoom(const Song& s, int room) {
  const StageSettings& st = roomops::roomAt(s, room);
  if (st.room == kNoId || st.room == s.masterId()) return nullptr;
  return s.mixerTrack(st.room);
}

namespace {
const StageSettings& stg(const Song& s, int room) { return roomops::roomAt(s, room); }
// Edits room `room`'s settings (one step of the song).
void editStage(Document& d, const std::string& label, int room, const std::function<void(StageSettings&)>& fn) {
  d.editSong(label, [room, &fn](Song& s) {
    if (StageSettings* st = roomops::roomAtMut(s, room)) fn(*st);
  });
}
// The room's decay (seconds) at `size`: the room type's own decay at its own size, longer or shorter
// with the size (x14 from 0 to 1).
double decayOfSize(const Song& s, double size, int room) {
  const StageSettings& st = stg(s, room);
  const rooms::Room& r = rooms::get(st.hasRoom() ? st.roomType : rooms::kStudio);
  return std::clamp(r.decay * std::pow(14.0, std::clamp(size, 0.0, 1.0) - r.size), 0.1, 20.0);
}
int roomSlot(const MixerTrack& m) {
  for (size_t k = 0; k < m.slots.size(); ++k)
    if (m.slots[k].plugin.type == "gl.reverb") return static_cast<int>(k);
  return -1;
}
}  // namespace

int spaceSlot(const MixerTrack& m) { return roomSlot(m); }

const char* roomTypeName(int type) { return rooms::get(type).name; }
const char* roomTypeHint(int type) { return rooms::get(type).hint; }
float roomSendLevel(const Song& s, int room) {
  const StageSettings& st = stg(s, room);
  return static_cast<float>(std::pow(10.0, rooms::get(st.hasRoom() ? st.roomType : rooms::kStudio).sendDb / 20.0));
}

double roomSize(const Song& s, int room) {
  const MixerTrack* r = stageRoom(s, room);
  const int k = r ? roomSlot(*r) : -1;
  const StageSettings& st = stg(s, room);
  if (k < 0) return rooms::get(st.hasRoom() ? st.roomType : rooms::kStudio).size;
  const auto& ps = r->slots[static_cast<size_t>(k)].plugin.params;
  return static_cast<size_t>(pp::RvbSize) < ps.size() ? ps[static_cast<size_t>(pp::RvbSize)] : 0.5;
}

int addRoomSends(Document& d, const std::vector<ObjectId>& tracks, int room) {
  const MixerTrack* sp = stageRoom(d.song(), room);
  if (!sp) return 0;
  const ObjectId rid = sp->id, master = d.song().masterId();
  int n = 0;
  for (ObjectId id : tracks) {
    const MixerTrack* t = d.song().mixerTrack(id);
    if (!t || id == master || id == rid || roomops::isSpaceTrack(d.song(), id)) continue;
    if (const Send* sd = findSend(*t, rid)) {
      if (!sd->stageRoom && !sd->sidechain) n += setSendRoom(d, id, rid, true) ? 1 : 0;
      continue;
    }
    if (!routeProblem(d.song(), id, rid).empty()) continue;  // the room feeds this track: no loop
    if (d.setSend(id, rid, roomSendLevel(d.song(), room)) && setSendRoom(d, id, rid, true)) ++n;
  }
  return n;
}

// The chosen room type's reverb settings on the room's space track (inside a group).
bool applyRoom(Document& d, int room);

ObjectId ensureStageRoom(Document& d, const std::vector<ObjectId>& tracks, const std::string& label, int room) {
  d.endGesture();
  d.beginGroup(label);
  ObjectId sp = stageRoom(d.song(), room) ? stg(d.song(), room).room : kNoId;
  if (!stg(d.song(), room).hasRoom()) {  // a room is asked for: the studio unless one is chosen
    const float strength = rooms::get(rooms::kStudio).depthStrength;
    editStage(d, label, room, [strength](StageSettings& st) {
      st.roomType = static_cast<uint8_t>(rooms::kStudio);
      st.depthStrength = strength;
    });
  }
  if (sp == kNoId) {
    sp = d.addMixerTrack();
    if (sp == kNoId || !d.song().mixerTrack(sp)) {
      d.endGroup();
      return kNoId;
    }
    const std::string name = roomops::spaceTrackName(d.song(), room);
    const ObjectId rid = roomops::roomIdAt(d.song(), room);
    const bool surr = d.song().surround.on();
    d.editMixerTrack(sp, label, [&name, rid, surr](MixerTrack& m) {
      m.name = name;
      m.color = 0x5E7A8C;
      m.room = rid;
      if (surr) surround::placeSpaceTrack(m);  // K-480: the room's tail behind the listener, all round
    });
    if (d.setSlotPlugin(sp, 0, "gl.reverb")) {
      d.setParam(slotParam(sp, 0, pp::RvbDry), 0.0, false);
      d.setParam(slotParam(sp, 0, pp::RvbWet), 1.0, false);
      d.setParam(slotParam(sp, 0, pp::RvbPreDelay), 0.0, false);  // each track brings its own pre-delay
    }
    editStage(d, label, room, [sp](StageSettings& st) { st.room = sp; });
    applyRoom(d, room);
  }
  if (const MixerTrack* r = stageRoom(d.song(), room); r && r->muted) d.setParam(mixerParam(sp, MixerParam::Mute), 0.0, false);
  addRoomSends(d, tracks, room);
  d.endGroup();
  d.endGesture();
  return sp;
}

bool applyRoom(Document& d, int room) {
  const MixerTrack* r = stageRoom(d.song(), room);
  const int k = r ? roomSlot(*r) : -1;
  if (k < 0 || !stg(d.song(), room).hasRoom()) return false;
  const rooms::Room& rt = rooms::get(stg(d.song(), room).roomType);
  const ObjectId id = r->id;
  bool changed = false;
  const std::pair<pp::Reverb, double> values[] = {
      {pp::RvbModel, rt.model},     {pp::RvbSize, rt.size},       {pp::RvbDecayTime, rt.decay}, {pp::RvbLowCut, rt.lowCut},
      {pp::RvbHighCut, rt.highCut}, {pp::RvbDampHz, rt.dampHz},   {pp::RvbBassMult, rt.bass},   {pp::RvbDiffusion, rt.diffusion},
      {pp::RvbEarly, rt.er},        {pp::RvbModDepth, rt.mod}};
  for (const auto& [p, v] : values) changed = d.setParam(slotParam(id, k, p), v, false) || changed;
  return changed;
}

bool setRoomType(Document& d, int type, const std::vector<ObjectId>& tracks, int room) {
  type = std::clamp(type, 0, kRoomTypes - 1);
  const Song& s0 = d.song();
  const bool same = stg(s0, room).roomType == type && (type == 0 || (stageRoom(s0, room) && !stageRoom(s0, room)->muted));
  if (same) return false;
  d.endGesture();
  d.beginGroup("room type");
  const float before = roomSendLevel(d.song(), room);
  const float strength = rooms::get(type).depthStrength;
  editStage(d, "room type", room, [type, strength](StageSettings& st) {
    st.roomType = static_cast<uint8_t>(type);
    if (type != 0) st.depthStrength = strength;
  });
  if (type == 0) {
    if (const MixerTrack* r = stageRoom(d.song(), room); r && !r->muted) d.setParam(mixerParam(r->id, MixerParam::Mute), 1.0, false);
  } else {
    const bool made = stageRoom(d.song(), room) != nullptr;
    const ObjectId sp = ensureStageRoom(d, tracks, "room type", room);
    if (made) applyRoom(d, room);
    // Room sends nobody changed follow the room's own level.
    const float after = roomSendLevel(d.song(), room);
    if (sp != kNoId && after != before) {
      std::vector<ObjectId> follow;
      for (const auto& m : d.song().mixer)
        for (const auto& sd : m.sends)
          if (sd.to == sp && sd.stageRoom && std::fabs(sd.level - before) < 1e-6f) follow.push_back(m.id);
      for (ObjectId id : follow) d.setSend(id, sp, after);
    }
  }
  d.endGroup();
  d.endGesture();
  return true;
}

bool setRoomSize(Document& d, double size, bool merge, int room) {
  const MixerTrack* r = stageRoom(d.song(), room);
  const int k = r ? roomSlot(*r) : -1;
  if (k < 0) return false;
  const ObjectId id = r->id;
  size = std::clamp(size, 0.0, 1.0);
  bool changed = d.setParam(slotParam(id, k, pp::RvbSize), size, merge);
  changed = d.setParam(slotParam(id, k, pp::RvbDecayTime), decayOfSize(d.song(), size, room), merge) || changed;
  return changed;
}

bool setRoomOn(Document& d, bool on, int room) {
  const MixerTrack* r = stageRoom(d.song(), room);
  if (!r || r->muted == !on) return false;
  return d.setParam(mixerParam(r->id, MixerParam::Mute), on ? 0.0 : 1.0, false);
}

bool setPanLaw(Document& d, PanLaw law) {
  if (d.song().panLaw == law) return false;
  d.editSong("pan law", [law](Song& s) { s.panLaw = law; });
  return true;
}

bool setDepthStrength(Document& d, double strength, bool merge, int room) {
  const float v = static_cast<float>(std::clamp(strength, 0.0, 1.0));
  if (stg(d.song(), room).depthStrength == v) return false;
  if (!merge) d.endGesture();
  editStage(d, "stage depth", room, [v](StageSettings& st) { st.depthStrength = v; });
  return true;
}

bool setRoomWidth(Document& d, double width, bool merge, int room) {
  const float v = static_cast<float>(std::clamp(width, 0.0, 1.5));
  if (stg(d.song(), room).width == v) return false;
  if (!merge) d.endGesture();
  editStage(d, "room width", room, [v](StageSettings& st) { st.width = v; });
  return true;
}

std::vector<ObjectId> routedFrom(const Song& s, ObjectId track) {
  std::vector<ObjectId> out;
  const MixerTrack* t = s.mixerTrack(track);
  if (!t) return out;
  for (const auto& m : s.mixer)
    if (findSend(*t, m.id)) out.push_back(m.id);
  return out;
}

std::vector<ObjectId> routedTo(const Song& s, ObjectId track) {
  std::vector<ObjectId> out;
  for (const auto& m : s.mixer)
    if (findSend(m, track)) out.push_back(m.id);
  return out;
}

double sendGain(const Song& s, ObjectId from, ObjectId to) {
  const MixerTrack* t = s.mixerTrack(from);
  const Send* sd = t ? findSend(*t, to) : nullptr;
  if (!sd) return 0.0;
  if (sd->preFader) return sd->level;
  const double x = t->volume / 0.8;  // fader taper (dsp::faderGain) and balance pan law, left channel
  const double l = t->pan > 0 ? 1.0 - t->pan : 1.0;
  return sd->level * x * x * l;
}

RouteLayout routeLayout(const Song& s) {
  RouteLayout L;
  const size_t n = s.mixer.size();
  L.column.assign(n, 0);
  for (size_t i = 0; i < n; ++i)
    for (const auto& sd : s.mixer[i].sends) {
      int j = s.mixerIndex(sd.to);
      if (j >= 0) L.edges.push_back({static_cast<int>(i), j, sd.level, sd.sidechain, sd.preFader});
    }
  // Longest path from the sources, in processing order (sources first).
  for (ObjectId id : mixerOrder(s)) {
    int i = s.mixerIndex(id);
    if (i < 0) continue;
    for (const auto& sd : s.mixer[static_cast<size_t>(i)].sends) {
      int j = s.mixerIndex(sd.to);
      if (j >= 0) L.column[static_cast<size_t>(j)] = std::max(L.column[static_cast<size_t>(j)], L.column[static_cast<size_t>(i)] + 1);
    }
  }
  int maxCol = 0;
  for (size_t i = 1; i < n; ++i) maxCol = std::max(maxCol, L.column[i]);
  if (n) L.column[0] = std::max(L.column[0], maxCol + 1);  // the master is always rightmost
  L.columns = n ? L.column[0] + 1 : 1;
  return L;
}

// ------------------------------------------------------------------ strip ----

bool setMono(Document& d, const std::vector<ObjectId>& tracks, bool mono) {
  return editEach(d, tracks, mono ? "make track mono" : "make track stereo",
                  [mono](MixerTrack& m) { m.stereoSep = mono ? -1.0f : 0.0f; });
}

bool setSwap(Document& d, const std::vector<ObjectId>& tracks, bool swap) {
  return editEach(d, tracks, "swap left and right", [swap](MixerTrack& m) { m.swapLR = swap; });
}

bool setPolarity(Document& d, const std::vector<ObjectId>& tracks, bool invert) {
  return editEach(d, tracks, "reverse polarity", [invert](MixerTrack& m) { m.invertPolarity = invert; });
}

bool setDisabled(Document& d, const std::vector<ObjectId>& tracks, bool disabled) {
  return editEach(d, tracks, disabled ? "disable mixer track" : "enable mixer track",
                  [disabled](MixerTrack& m) { m.disabled = disabled; });
}

bool setThreaded(Document& d, const std::vector<ObjectId>& tracks, bool threaded) {
  return editEach(d, tracks, "threaded processing", [threaded](MixerTrack& m) { m.threaded = threaded; });
}

bool setLatencyOffset(Document& d, ObjectId track, int samples) {
  samples = std::clamp(samples, 0, kMaxManualLatency);
  return editEach(d, {track}, "set track latency", [samples](MixerTrack& m) { m.latencyOffset = samples; });
}

int resetManualLatency(Document& d) {
  std::vector<ObjectId> ids;
  for (const auto& m : d.song().mixer)
    if (m.latencyOffset) ids.push_back(m.id);
  editEach(d, ids, "reset manual latency", [](MixerTrack& m) { m.latencyOffset = 0; });
  return static_cast<int>(ids.size());
}

int latencyFromMs(double ms, double sampleRate) {
  return std::clamp(static_cast<int>(std::lround(ms * sampleRate / 1000.0)), 0, kMaxManualLatency);
}

int latencyFromBeats(double beats, double tempo, double sampleRate) {
  return tempo > 0 ? latencyFromMs(beats * 60000.0 / tempo, sampleRate) : 0;
}

int resetTracks(Document& d, const std::vector<ObjectId>& tracks) {
  int n = 0;
  d.beginGroup("reset mixer tracks");
  for (ObjectId id : tracks)
    n += editEach(d, {id}, "reset mixer track", [](MixerTrack& m) {
      const MixerTrack def;
      m.volume = def.volume, m.pan = def.pan, m.stereoSep = def.stereoSep, m.depth = def.depth, m.focus = def.focus;
      m.muted = def.muted, m.solo = def.solo, m.invertPolarity = def.invertPolarity, m.swapLR = def.swapLR;
      m.disabled = def.disabled, m.latencyOffset = def.latencyOffset, m.threaded = def.threaded;
      m.eqGain = def.eqGain, m.eqFreq = def.eqFreq, m.eqQ = def.eqQ;
    }) ? 1 : 0;
  d.endGroup();
  return n;
}

int resetParams(Document& d, const std::vector<ObjectId>& tracks, const std::vector<MixerParam>& params) {
  int n = 0;
  d.endGesture();  // never merged into an earlier change of the same control
  d.beginGroup("reset mixer tracks");
  for (ObjectId id : tracks) {
    bool changed = false;
    for (MixerParam p : params) {
      const ParamId pid = mixerParam(id, p);
      const auto desc = describeParam(d.song(), pid);
      const auto cur = getParam(d.song(), pid);
      if (desc && cur && !desc->isDefault(*cur)) changed = d.setParam(pid, desc->def, false) || changed;
    }
    n += changed ? 1 : 0;
  }
  d.endGroup();
  d.endGesture();
  return n;
}

std::set<ObjectId> allInserts(const Song& s) {
  std::set<ObjectId> out;
  for (const auto& m : s.mixer)
    if (m.id != s.masterId()) out.insert(m.id);
  return out;
}

// -------------------------------------------------- layout, groups, looks ----

bool setDock(Document& d, const std::vector<ObjectId>& tracks, MixerDock dock) {
  std::vector<ObjectId> ids;
  for (ObjectId id : tracks)
    if (id != d.song().masterId()) ids.push_back(id);
  return editEach(d, ids, "dock mixer track", [dock](MixerTrack& m) { m.dock = static_cast<int>(dock); });
}

bool setIcon(Document& d, const std::vector<ObjectId>& tracks, int icon) {
  // J-211: the FL number follows the icon (exported as it is, see trackicon::exportFl).
  const int ic = trackicon::info(icon) ? icon : 0;
  return editEach(d, tracks, "change mixer track icon", [ic](MixerTrack& m) { m.icon = ic, m.flIcon = trackicon::toFl(ic); });
}

bool setColor(Document& d, const std::vector<ObjectId>& tracks, Rgb color) {
  return editEach(d, tracks, "change mixer track colour", [color](MixerTrack& m) { m.color = color; });
}

bool gradientColor(Document& d, const std::vector<ObjectId>& tracks) {
  std::vector<ObjectId> order = inMixerOrder(d.song(), std::set<ObjectId>(tracks.begin(), tracks.end()));
  if (order.size() < 3) return false;
  const Rgb a = d.song().mixerTrack(order.front())->color, b = d.song().mixerTrack(order.back())->color;
  d.beginGroup("gradient colour");
  for (size_t i = 0; i < order.size(); ++i) {
    Rgb c = lerpRgb(a, b, static_cast<double>(i) / static_cast<double>(order.size() - 1));
    d.editMixerTrack(order[i], "gradient colour", [c](MixerTrack& m) { m.color = c; });
  }
  d.endGroup();
  return true;
}

bool setGroup(Document& d, const std::vector<ObjectId>& tracks, const std::string& group) {
  // K-238: tracks joining a group take its link (a new group starts linked or not as asked).
  const auto members = groupMembers(d.song(), group);
  bool link = false;
  for (ObjectId id : members)
    if (std::find(tracks.begin(), tracks.end(), id) == tracks.end())
      if (const MixerTrack* m = d.song().mixerTrack(id)) link = m->groupLink;
  bool folded = false;  // GitHub #58: and its folded state
  bool armTogether = false;  // K-358 R2: and Arm together
  for (ObjectId id : members)
    if (std::find(tracks.begin(), tracks.end(), id) == tracks.end())
      if (const MixerTrack* m = d.song().mixerTrack(id)) folded = folded || m->groupFolded, armTogether = armTogether || m->groupArm;
  return editEach(d, tracks, group.empty() ? "ungroup mixer tracks" : "group mixer tracks", [&group, link, folded, armTogether](MixerTrack& m) {
    m.group = group;
    m.groupLink = !group.empty() && link;
    m.groupFolded = !group.empty() && folded;
    m.groupArm = !group.empty() && armTogether;
  });
}

bool createGroup(Document& d, const std::vector<ObjectId>& tracks, const std::string& group, bool linked) {
  if (group.empty() || tracks.empty()) return false;
  return editEach(d, tracks, "group mixer tracks", [&group, linked](MixerTrack& m) {
    m.group = group;
    m.groupLink = linked;
    m.groupFolded = false;  // GitHub #58: a new group starts open
    m.groupArm = false;     // K-358 R2: and arms its tracks one by one
  });
}

bool setGroupLink(Document& d, const std::string& group, bool linked) {
  return editEach(d, groupMembers(d.song(), group), linked ? "link mixer group" : "unlink mixer group",
                  [linked](MixerTrack& m) { m.groupLink = linked; });
}

bool groupLinked(const Song& s, const std::string& group) {
  if (group.empty()) return false;
  for (const auto& m : s.mixer)
    if (m.group == group && m.groupLink) return true;
  return false;
}

std::vector<ObjectId> linkedPartners(const Song& s, ObjectId track) {
  std::vector<ObjectId> out;
  const MixerTrack* t = s.mixerTrack(track);
  if (!t || t->group.empty() || !t->groupLink) return out;
  for (const auto& m : s.mixer)
    if (m.id != track && m.group == t->group && m.groupLink) out.push_back(m.id);
  return out;
}

bool toggleSolo(Document& d, ObjectId track) {
  const MixerTrack* t = d.song().mixerTrack(track);
  if (!t) return false;
  const bool on = !t->solo;
  std::vector<ObjectId> ids = linkedPartners(d.song(), track);
  ids.insert(ids.begin(), track);
  return editEach(d, ids, on ? "solo mixer track" : "unsolo mixer track", [on](MixerTrack& m) { m.solo = on; });
}

bool toggleMute(Document& d, ObjectId track) {
  const MixerTrack* t = d.song().mixerTrack(track);
  if (!t) return false;
  return d.setParam(mixerParam(track, MixerParam::Mute), t->muted ? 0.0 : 1.0, false);  // linked members follow (Document)
}

std::vector<std::string> groupNames(const Song& s) {
  std::vector<std::string> out;
  for (const auto& m : s.mixer)
    if (!m.group.empty() && std::find(out.begin(), out.end(), m.group) == out.end()) out.push_back(m.group);
  return out;
}

std::vector<ObjectId> groupMembers(const Song& s, const std::string& group) {
  std::vector<ObjectId> out;
  if (group.empty()) return out;
  for (const auto& m : s.mixer)
    if (m.group == group) out.push_back(m.id);
  return out;
}

std::string newGroupName(const Song& s) {
  std::vector<std::string> used = groupNames(s);
  for (int k = 1;; ++k) {
    std::string n = "Group " + std::to_string(k);
    if (std::find(used.begin(), used.end(), n) == used.end()) return n;
  }
}

std::vector<size_t> displayOrder(const Song& s) {
  std::vector<size_t> out;
  if (s.mixer.empty()) return out;
  out.push_back(0);
  for (int dock : {-1, 0, 1})
    for (size_t i = 1; i < s.mixer.size(); ++i)
      if (std::clamp(s.mixer[i].dock, -1, 1) == dock) out.push_back(i);
  return out;
}

std::vector<ObjectId> inMixerOrder(const Song& s, const std::set<ObjectId>& tracks) {
  std::vector<ObjectId> out;
  for (const auto& m : s.mixer)
    if (tracks.count(m.id)) out.push_back(m.id);
  return out;
}

// ----------------------------------------------------------------- tracks ----

std::vector<ObjectId> insertTracks(Document& d, int index, int count) {
  std::vector<ObjectId> out;
  const Song& s = d.song();
  if (s.mixer.empty() || count < 1) return out;
  count = std::min(count, kMaxMixerInserts + 1 - static_cast<int>(s.mixer.size()));
  if (count < 1) return out;
  index = gl::clampSafe(index, 1, static_cast<int>(s.mixer.size()));
  d.editSong(count == 1 ? "insert mixer track" : "insert mixer tracks", [&](Song& x) {  // count-ok: an undo label (English data, kept in the history)
    for (int k = 0; k < count; ++k) {
      MixerTrack t;
      t.id = x.allocateId();
      t.sends.push_back({x.masterId(), 1.0f, false, false});
      x.mixer.push_back(t);
      out.push_back(t.id);
    }
    // Added at the end, then moved into place: send levels and plugin targets that name later
    // tracks by their number follow them (core/TrackOrder.h).
    trackorder::reorderMixer(x, trackorder::mixerOrderAfterMove(x, out, index));
  });
  return out;
}

int growTo(Document& d, int inserts) {
  inserts = std::min(inserts, kMaxMixerInserts);
  const int have = static_cast<int>(d.song().mixer.size()) - 1;
  if (inserts <= have) return 0;
  return static_cast<int>(insertTracks(d, have + 1, inserts - have).size());
}

// ------------------------------------------------------------------ slots ----

int stepSlot(Document& d, ObjectId track, int slot, int steps) {
  const MixerTrack* t = d.song().mixerTrack(track);
  if (!t || slot < 0 || static_cast<size_t>(slot) >= t->slots.size() || t->slots[static_cast<size_t>(slot)].plugin.empty()) return slot;
  const int to = gl::clampSafe(slot + steps, 0, static_cast<int>(t->slots.size()) - 1);  // K-525: within the track's list
  if (to == slot) return slot;
  d.endGesture();  // each wheel notch is its own undo step
  return d.moveSlot(track, slot, to) ? to : slot;
}

int stepEffect(Document& d, ObjectId track, int slot, int steps) {
  const MixerTrack* t = d.song().mixerTrack(track);
  if (!t || steps == 0 || slot < 0 || static_cast<size_t>(slot) >= t->slots.size() || t->slots[static_cast<size_t>(slot)].plugin.empty())
    return slot;
  // the effect whose place it takes: `steps` effects on, or the last one there is
  const int n = static_cast<int>(t->slots.size()), dir = steps > 0 ? 1 : -1;
  int to = slot;
  for (int k = slot + dir, left = std::abs(steps); k >= 0 && k < n && left > 0; k += dir)
    if (!t->slots[static_cast<size_t>(k)].plugin.empty()) to = k, --left;
  if (to == slot) return slot;
  d.endGesture();  // each wheel notch is its own undo step
  // (moveSlot takes the effect out and puts it in at `to`: it lands just past the effect it passed)
  return d.moveSlot(track, slot, to) ? to : slot;
}

bool replaceChain(Document& d, ObjectId track, const char* label, const std::function<void(MixerTrack&)>& fn) {
  const MixerTrack* cur = d.song().mixerTrack(track);
  if (!cur) return false;
  const MixerTrack before = *cur;
  MixerTrack after = before;
  fn(after);
  d.beginGroup(label);
  for (int k = 0; k < static_cast<int>(before.slots.size()); ++k) {  // K-525: a shorter list drops the rest
    const size_t q = static_cast<size_t>(k);
    if (before.slots[q].plugin.type != (q < after.slots.size() ? after.slots[q].plugin.type : std::string())) d.dropSmartControls(track, k, label);
  }
  const bool ok = d.editMixerTrack(track, label, [&](MixerTrack& t) {
    fn(t);
    braid::dropReplaced(before, t);  // K-641
  });
  d.endGroup();
  return ok;
}

bool moveSlotTo(Document& d, ObjectId fromTrack, int fromSlot, ObjectId toTrack, int toSlot, bool copy) {
  const Song& s = d.song();
  const MixerTrack* src = s.mixerTrack(fromTrack);
  const MixerTrack* dst = s.mixerTrack(toTrack);
  if (!src || !dst || fromSlot < 0 || static_cast<size_t>(fromSlot) >= src->slots.size() || !fxslots::validSlot(toSlot)) return false;
  if (src->slots[static_cast<size_t>(fromSlot)].plugin.empty()) return false;
  if (fromTrack == toTrack && !copy) return fromSlot != toSlot && d.moveSlot(fromTrack, fromSlot, toSlot);
  // Target: free slot, or shift the slots from toSlot down (K-525: the list grows by one for it, up to 50).
  const bool shift = static_cast<size_t>(toSlot) < dst->slots.size() && !dst->slots[static_cast<size_t>(toSlot)].plugin.empty();
  if (shift && fxslots::lastFilled(*dst) >= kMaxEffectSlots - 1) return false;
  if (fromTrack == toTrack && shift) return false;  // copying onto a taken slot of the same track
  d.editSong(copy ? "copy effect" : "move effect", [&](Song& x) {
    MixerTrack* a = x.mixerTrack(fromTrack);
    MixerTrack* b = x.mixerTrack(toTrack);
    if (a != b) braid::recordsAcrossTracks(*a, fromSlot, *b, toSlot, shift, copy);  // K-641
    EffectSlot moved = a->slots[static_cast<size_t>(fromSlot)];
    if (!copy) a->slots[static_cast<size_t>(fromSlot)] = EffectSlot{};
    if (shift) {
      if (!b->slots.back().plugin.empty()) b->slots.emplace_back();  // K-525: room for the last effect
      b->slots.pop_back();
      b->slots.insert(b->slots.begin() + toSlot, moved);
    } else {
      fxslots::reach(*b, toSlot);
      b->slots[static_cast<size_t>(toSlot)] = moved;
    }
    fxslots::normalize(*a);
    fxslots::normalize(*b);
    // Parameter references follow: shifted slots of the target track, and
    // (when moving) the moved effect itself.
    auto remap = [&](ObjectId& owner, uint32_t& index) {
      int sl = 0;
      if (!copy && slotParamOf(owner, index, fromTrack, sl) && sl == fromSlot) {
        owner = toTrack;
        index = kSlotBase + static_cast<uint32_t>(toSlot) * kSlotStride + (index - kSlotBase) % kSlotStride;
        return;
      }
      if (shift && slotParamOf(owner, index, toTrack, sl) && sl >= toSlot)
        index = kSlotBase + static_cast<uint32_t>(sl + 1) * kSlotStride + (index - kSlotBase) % kSlotStride;
    };
    for (auto& l : x.modLinks) {
      remap(l.owner, l.index);
      if (!copy && l.sourceOwner == fromTrack && l.sourceSlot == fromSlot) {
        l.sourceOwner = toTrack;
        l.sourceSlot = toSlot;
      } else if (shift && l.sourceOwner == toTrack && l.sourceSlot >= toSlot) {
        ++l.sourceSlot;
      }
    }
    for (auto& l : x.links) remap(l.owner, l.index);
    for (auto& au : x.automations) remap(au.owner, au.index);
    // K-641: pattern automation and the rack's lanes too. Both have one lane per parameter: one that an effect
    // removed earlier left on the slot the moved one takes gives way to the moved one's.
    auto follow = [&](auto& lanes) {
      std::set<uint32_t> coming;  // the parameters the moved effect has a lane for, as numbered in its new slot
      int sl = 0;
      if (!copy)
        for (const auto& l : lanes)
          if (slotParamOf(l.owner, l.index, fromTrack, sl) && sl == fromSlot)
            coming.insert(kSlotBase + static_cast<uint32_t>(toSlot) * kSlotStride + (l.index - kSlotBase) % kSlotStride);
      if (!shift && !coming.empty())
        lanes.erase(std::remove_if(lanes.begin(), lanes.end(), [&](const auto& l) { return l.owner == toTrack && coming.count(l.index) > 0; }), lanes.end());
      for (auto& l : lanes) remap(l.owner, l.index);
    };
    for (auto& p : x.patterns) follow(p.automation);
    follow(x.rackAutoLanes);
    // K-112D D7 (R13-01): Smart Control mappings follow their plugin too. One whose effect leaves its
    // strip (moved to another track) is dropped: the strip's screen control goes back to the pane's
    // pick, and never drives what now sits in the old slot.
    auto& sc = x.smooth.controls;
    sc.erase(std::remove_if(sc.begin(), sc.end(),
                            [&](const SmartControlMap& c) {
                              int sl = 0;
                              return !copy && fromTrack != toTrack && slotParamOf(c.owner, c.index, fromTrack, sl) && sl == fromSlot;
                            }),
             sc.end());
    for (auto& c : sc) {
      remap(c.owner, c.index);
    }
  });
  return true;
}

// ------------------------------------------------------------ track state ----

std::string trackStateText(const MixerTrack& t) {
  Json j = mixerTrackToJson(t);
  j.object.erase("id");
  j.object.erase("sends");
  j.object.erase("solo");
  j.object.erase("dock");
  j.object.erase("namedBy");
  j.object.erase("group");
  j.object.erase("groupLink");  // K-238
  j.object.erase("hidden");  // GitHub #58: how the mixer shows the strip belongs to the project
  j.object.erase("narrow");
  j.object.erase("groupFolded");
  j.object.erase("groupArm");  // K-358 R2: a group setting
  j.object.erase("armed");
  j.object.erase("roomId");  // K-224: a track's Stage room belongs to the project, not to the sound
  j.object["format"] = Json::makeString(kTrackStateTag);
  j.object["version"] = Json::makeNumber(1);
  return jsonStringify(j) + "\n";
}

bool applyTrackState(Document& d, ObjectId track, const std::string& text, std::string* err) {
  const MixerTrack* cur = d.song().mixerTrack(track);
  if (!cur) {
    if (err) *err = "No such mixer track";
    return false;
  }
  Json j;
  if (!jsonParse(text, j) || j.text("format") != kTrackStateTag) {
    if (err) *err = "Not a mixer track state file";
    return false;
  }
  MixerTrack loaded;
  mixerTrackFromJson(j, loaded);
  loaded.id = cur->id;
  loaded.sends = cur->sends;
  loaded.solo = cur->solo;
  loaded.dock = cur->dock;
  loaded.group = cur->group;
  loaded.groupLink = cur->groupLink;  // K-238
  loaded.hidden = cur->hidden;  // GitHub #58
  loaded.narrow = cur->narrow;
  loaded.groupFolded = cur->groupFolded;
  loaded.groupArm = cur->groupArm;  // K-358 R2
  loaded.armed = cur->armed;
  loaded.recordSafe = cur->recordSafe;  // K-123
  loaded.room = cur->room;  // K-224: loading a sound never moves the track to another room
  d.beginGroup("load mixer track state");
  for (size_t k = 0; k < cur->slots.size(); ++k) {  // links into the replaced effects no longer apply
    const std::string& now = cur->slots[k].plugin.type;
    if (!now.empty() && (k >= loaded.slots.size() || now != loaded.slots[k].plugin.type)) d.setSlotPlugin(track, static_cast<int>(k), "");
    cur = d.song().mixerTrack(track);  // (the edit may have shortened the list)
    if (!cur) break;
  }
  bool ok = d.editMixerTrack(track, "load mixer track state", [&](MixerTrack& m) { m = loaded; });
  d.endGroup();
  return ok;
}

bool saveTrackState(const std::string& path, const MixerTrack& t, std::string* err) {
  return writeFileAtomic(path, trackStateText(t), err);
}

bool loadTrackState(Document& d, ObjectId track, const std::string& path, std::string* err) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (err) *err = "Cannot read " + path;
    return false;
  }
  std::stringstream ss;
  ss << in.rdbuf();
  return applyTrackState(d, track, ss.str(), err);
}

// ------------------------------------------------------------------ stems ----

Song stemSong(const Song& s, ObjectId track) {
  Song x = s;
  const ObjectId master = x.masterId();
  if (track == master || !x.mixerTrack(track)) return x;
  x.video = SongVideo{};  // K-94: the video's sound goes straight to the Master, it is on no track
  // Everything that feeds `track` (by sends, sidechains or send effects).
  std::set<ObjectId> feeds{track};
  bool grew = true;
  while (grew) {
    grew = false;
    for (const auto& m : x.mixer) {
      if (feeds.count(m.id)) continue;
      bool in = false;
      for (const auto& sd : m.sends) in = in || feeds.count(sd.to);
      for (const auto& sl : m.slots)  // send effects: parameter 0 is the destination track number
        if (sl.plugin.type == "gl.send" && !sl.plugin.params.empty()) {
          int to = static_cast<int>(std::lround(sl.plugin.params[0]));
          in = in || (to >= 0 && static_cast<size_t>(to) < x.mixer.size() && feeds.count(x.mixer[static_cast<size_t>(to)].id));
        }
      if (in) grew = feeds.insert(m.id).second || grew;
    }
  }
  for (auto& m : x.mixer) {
    m.solo = false;
    if (m.id == master) {  // neutral master: unity, no effects, no EQ
      MixerTrack def;
      m.slots.assign(kDefaultEffectSlots, EffectSlot{});
      m.volume = def.volume, m.pan = def.pan, m.stereoSep = def.stereoSep, m.depth = def.depth, m.focus = def.focus;
      m.muted = false, m.invertPolarity = false, m.swapLR = false, m.disabled = false, m.latencyOffset = 0;
      m.eqGain = def.eqGain;
    } else if (m.id == track) {
      m.sends = {{master, 1.0f, false, false}};
    } else if (!feeds.count(m.id)) {
      m.muted = true;
    }
  }
  // J-20: only the stem's own signal. Tracks feeding it keep just the routes
  // that lead into it (a direct send to the master would leak), and channels
  // that play into tracks outside the stem — or straight into the master —
  // are silent.
  for (auto& m : x.mixer)
    if (m.id != master && m.id != track && feeds.count(m.id))
      m.sends.erase(std::remove_if(m.sends.begin(), m.sends.end(), [&](const Send& sd) { return !feeds.count(sd.to); }), m.sends.end());
  for (auto& c : x.channels)
    if (!feeds.count(c.mixerTrack == kNoId ? master : c.mixerTrack)) c.muted = true;
  // Links and automation that drive the master would colour every stem.
  x.modLinks.erase(std::remove_if(x.modLinks.begin(), x.modLinks.end(), [&](const ModLink& l) { return l.owner == master; }),
                   x.modLinks.end());
  return x;
}

std::vector<StemJob> stemJobs(const Song& s, const std::vector<ObjectId>& tracks, const std::string& dir, const std::string& base) {
  std::vector<StemJob> out;
  std::set<std::string> used;
  auto safe = [](std::string n) {
    for (char& c : n)
      if (!(std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_' || c == '.')) c = '_';
    while (!n.empty() && (n.back() == ' ' || n.back() == '.')) n.pop_back();
    return n.empty() ? std::string("track") : n;
  };
  for (ObjectId id : inMixerOrder(s, std::set<ObjectId>(tracks.begin(), tracks.end()))) {
    const int i = s.mixerIndex(id);
    StemJob j;
    j.track = id;
    j.name = mixerTrackName(s, static_cast<size_t>(i));
    char num[8];
    std::snprintf(num, sizeof num, "%02d", i);
    std::string stem = (base.empty() ? std::string() : safe(base) + "_") + (i == 0 ? std::string("Master") : std::string(num) + "_" + safe(j.name));
    std::string f = stem;
    for (int k = 2; used.count(f); ++k) f = stem + "_" + std::to_string(k);
    used.insert(f);
    j.file = (dir.empty() ? std::string() : dir + "/") + f + ".wav";
    out.push_back(std::move(j));
  }
  return out;
}

// ------------------------------------------------------- K-358 R2: record groups ----
bool setGroupArm(Document& d, const std::string& group, bool on) {
  if (group.empty()) return false;
  return editEach(d, groupMembers(d.song(), group), on ? "arm the group together" : "arm the group's tracks one by one",
                  [on](MixerTrack& m) { m.groupArm = on; });
}

bool groupArmed(const Song& s, const std::string& group) {
  if (group.empty()) return false;
  for (const auto& m : s.mixer)
    if (m.group == group && m.groupArm) return true;
  return false;
}

ArmState groupArmState(const Song& s, const std::string& group) {
  int n = 0, armed = 0;
  for (const auto& m : s.mixer)
    if (!group.empty() && m.group == group && (m.armed || !m.recordSafe)) ++n, armed += m.armed ? 1 : 0;  // (a safe track cannot arm)
  return armed == 0 ? ArmState::None : armed == n ? ArmState::All : ArmState::Some;
}

ArmResult armTracks(Document& d, ObjectId track, bool on, bool stereoInput) {
  ArmResult r;
  const Song& s = d.song();
  const MixerTrack* t = s.mixerTrack(track);
  if (!t || track == s.masterId()) return r;
  std::vector<ObjectId> targets;
  if (t->groupArm && !t->group.empty())
    targets = groupMembers(s, t->group);
  else
    targets = {track};
  std::vector<ObjectId> edit;
  for (ObjectId id : targets) {
    const MixerTrack* m = s.mixerTrack(id);
    if (!m) continue;
    if (on && m->recordSafe) {
      r.skipped.push_back(id);
      continue;
    }
    edit.push_back(id);
  }
  const char* label = targets.size() > 1 ? (on ? "arm group for recording" : "disarm group") : (on ? "arm track for recording" : "disarm track");
  r.changed = editEach(d, edit, label, [on, stereoInput](MixerTrack& m) {
    m.armed = on;
    if (on && m.input < 0) {  // no input yet: the first input (a pair when there is one)
      m.input = 0;
      m.inputStereo = stereoInput;
    }
  });
  return r;
}

ArmResult toggleGroupArm(Document& d, const std::string& group, bool stereoInput) {
  const std::vector<ObjectId> members = groupMembers(d.song(), group);
  if (members.empty()) return {};
  return armTracks(d, members.front(), groupArmState(d.song(), group) != ArmState::All, stereoInput);
}

}  // namespace gl::mixops
