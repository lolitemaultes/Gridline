// Gridline — channel rack group bus routing (see GroupBus.h).
#include "GroupBus.h"
#include <algorithm>
#include "Document.h"
#include "Song.h"

namespace gl::groupBus {

ObjectId bus(const Song& s, int g) {
  if (g < 0 || static_cast<size_t>(g) >= s.channelGroups.size()) return kNoId;
  const ObjectId id = s.channelGroups[static_cast<size_t>(g)].mixerBus;
  return id != kNoId && s.mixerTrack(id) ? id : kNoId;
}

int groupForBus(const Song& s, ObjectId track) {
  if (track == kNoId) return -1;
  for (size_t g = 0; g < s.channelGroups.size(); ++g)
    if (s.channelGroups[g].mixerBus == track) return static_cast<int>(g);
  return -1;
}

bool isBus(const Song& s, ObjectId track) { return groupForBus(s, track) >= 0; }

std::vector<ObjectId> memberTracks(const Song& s, int g) {
  std::vector<ObjectId> out;
  if (g < 0 || static_cast<size_t>(g) >= s.channelGroups.size()) return out;
  const ObjectId master = s.masterId();
  for (size_t i = 1; i < s.mixer.size(); ++i) {
    const ObjectId id = s.mixer[i].id;
    for (const auto& c : s.channels)
      if (c.group == g && (c.mixerTrack == id || (c.mixerTrack == kNoId && master == id))) {
        out.push_back(id);
        break;
      }
  }
  return out;
}

bool setBus(Document& d, int g, ObjectId target) {
  const Song& s = d.song();
  if (g < 0 || static_cast<size_t>(g) >= s.channelGroups.size()) return false;
  const ObjectId master = s.masterId();
  if (target == master) target = kNoId;
  if (target != kNoId && !s.mixerTrack(target)) return false;
  const ObjectId old = bus(s, g);
  const GroupRouteMode mode = s.channelGroups[static_cast<size_t>(g)].routeMode;
  const std::vector<ObjectId> tracks = memberTracks(s, g);
  // The engine needs an acyclic send graph.
  if (target != kNoId)
    for (ObjectId t : tracks)
      if (t != target && !canRoute(s, t, target)) return false;
  const uint64_t rev = d.revision();
  d.editSong(target == kNoId ? "clear group bus" : "route group to bus", [&](Song& x) {
    x.channelGroups[static_cast<size_t>(g)].mixerBus = target;
    for (ObjectId id : tracks) {
      MixerTrack* m = x.mixerTrack(id);
      if (!m) continue;
      if (target == kNoId) {
        // Back to direct: remove the old bus send and make sure there is a master send.
        bool toMaster = false;
        for (const auto& sd : m->sends) toMaster = toMaster || sd.to == master;
        for (auto& sd : m->sends)
          if (sd.to == old) sd.to = master, toMaster = true;
        if (!toMaster) m->sends.push_back(Send{master, 1.0f, false});
      } else {
        auto it = std::find_if(m->sends.begin(), m->sends.end(), [&](const Send& sd) { return sd.to == target; });
        if (it != m->sends.end()) {
          it->level = 1.0f;
          it->sidechain = false;
        } else {
          m->sends.push_back(Send{target, 1.0f, false});
        }
        if (mode == GroupRouteMode::Send) {
          // Layered sends: keep the direct master send as well.
          const bool toMaster = std::any_of(m->sends.begin(), m->sends.end(), [&](const Send& sd) { return sd.to == master; });
          if (!toMaster) m->sends.push_back(Send{master, 1.0f, false});
        } else {
          // Bus/submix: replace the direct master send with the bus send.
          m->sends.erase(std::remove_if(m->sends.begin(), m->sends.end(),
                                        [&](const Send& sd) { return sd.to == master; }),
                         m->sends.end());
        }
      }
    }
  });
  return d.revision() != rev;
}

static ObjectId findSpareMixerTrack(const Song& s) {
  const ObjectId master = s.masterId();
  for (size_t i = 1; i < s.mixer.size(); ++i) {
    const ObjectId id = s.mixer[i].id;
    if (id == kNoId || id == master) continue;
    bool used = false;
    for (const auto& cg : s.channelGroups) if (cg.mixerBus == id) { used = true; break; }
    if (used) continue;
    for (const auto& ch : s.channels) if (ch.mixerTrack == id) { used = true; break; }
    if (used) continue;
    // also avoid tracks that are targets of sends? keep simple: spare means no channel owns it and not a bus
    return id;
  }
  return kNoId;
}

ObjectId createBus(Document& d, int g) {
  const Song& s = d.song();
  if (g < 0 || static_cast<size_t>(g) >= s.channelGroups.size()) return kNoId;
  if (const ObjectId existing = bus(s, g); existing != kNoId) return existing;
  const ChannelGroup cg = s.channelGroups[static_cast<size_t>(g)];
  d.beginGroup("create group bus");
  ObjectId id = findSpareMixerTrack(d.song());
  if (id == kNoId) id = d.addMixerTrack();
  if (id == kNoId) {
    d.endGroup();
    return kNoId;
  }
  d.editMixerTrack(id, "create group bus", [&](MixerTrack& m) {
    m.name = cg.name;
    if (cg.color != 0) m.color = cg.color;
  });
  setBus(d, g, id);
  d.endGroup();
  return d.song().mixerTrack(id) ? id : kNoId;
}

bool setMode(Document& d, int g, GroupRouteMode mode) {
  const Song& s = d.song();
  if (g < 0 || static_cast<size_t>(g) >= s.channelGroups.size()) return false;
  if (s.channelGroups[static_cast<size_t>(g)].routeMode == mode) return false;
  const uint64_t rev = d.revision();
  d.editSong("set group route mode", [&](Song& x) {
    x.channelGroups[static_cast<size_t>(g)].routeMode = mode;
  });
  // Re-apply routing so the mode takes effect on existing sends.
  const ObjectId b = bus(d.song(), g);
  if (b != kNoId) setBus(d, g, b);
  return d.revision() != rev || bus(d.song(), g) != kNoId;
}

ObjectId autoRoute(Document& d, int g) {
  const ObjectId existing = bus(d.song(), g);
  if (existing != kNoId) {
    setBus(d, g, existing);
    return existing;
  }
  return createBus(d, g);
}

}  // namespace gl::groupBus
