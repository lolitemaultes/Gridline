// Gridline - K-405 Braid: the model (see braid.h). UI thread only: nothing here runs on the audio
// thread. The audio is the slots' and Junctions' as before.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include "../../core/Json.h"
#include "../../core/Params.h"
#include "../../core/Project.h"
#include "braid.h"

namespace gl::braid {

namespace {

// ------------------------------------------------------------------ helpers
Json num(double v) { return Json::makeNumber(v); }
Json str(const std::string& v) { return Json::makeString(v); }

bool isJunctionType(const std::string& t) { return t == "gl.patcher" || t == "gl.patcherfx"; }

const PluginInfo* infoOf(const std::string& type) { return findPlugin(type); }

bool isModulatorType(const std::string& type) {
  const PluginInfo* p = infoOf(type);
  return p && p->kind == PluginKind::Effect && !p->outputs.empty();
}

DevKind kindOf(const std::string& type) {
  const PluginInfo* p = infoOf(type);
  if (!p) return DevKind::Effect;
  if (p->kind == PluginKind::Generator) return DevKind::Instrument;
  if (p->kind == PluginKind::NoteFx) return DevKind::NoteFx;
  return p->outputs.empty() ? DevKind::Effect : DevKind::Modulator;
}

std::string slotKey(int slot) { return "s" + std::to_string(slot); }
std::string nodeKey(const std::string& owner, uint32_t node) { return owner + "/" + std::to_string(node); }

// "s3/17" -> owner "s3", node 17; "ch" -> "ch", 0.
void splitKey(const std::string& key, std::string& owner, uint32_t& node) {
  const size_t p = key.find('/');
  owner = p == std::string::npos ? key : key.substr(0, p);
  node = p == std::string::npos ? 0u : static_cast<uint32_t>(std::strtoul(key.c_str() + p + 1, nullptr, 10));
}
int slotOfKey(const std::string& owner) { return owner.size() > 1 && owner[0] == 's' ? std::atoi(owner.c_str() + 1) : -1; }

md::JLink audioLink(uint32_t s, int sp, uint32_t d, int dp, float gain = 1) {
  md::JLink l;
  l.kind = md::JKind::Audio, l.src = s, l.sp = sp, l.dst = d, l.dp = dp, l.gain = gain;
  return l;
}
md::JLink notesLink(uint32_t s, int sp, uint32_t d) {
  md::JLink l;
  l.kind = md::JKind::Notes, l.src = s, l.sp = sp, l.dst = d, l.dp = 0;
  return l;
}
bool hostSide(const md::JLink& l) { return l.kind == md::JKind::Audio && l.src == md::kJInputs && l.sp == 1; }
bool hostParam(const md::JLink& l) { return l.kind == md::JKind::Param && l.src == md::kJInputs; }

float hostValue(const PluginState& host, int hp) {
  return hp >= 0 && static_cast<size_t>(hp) < host.params.size() ? host.params[static_cast<size_t>(hp)] : 0.0f;
}

// The value a host parameter link puts on its target (what the runtime's applyCtl does).
float drivenValue(const md::JNode& n, const md::JLink& l, float v) {
  const PluginInfo* info = infoOf(n.plugin.type);
  if (!info || l.dp < 0 || static_cast<size_t>(l.dp) >= info->params.size()) return 0;
  const ParamDesc& d = info->params[static_cast<size_t>(l.dp)];
  return static_cast<float>(d.fromNormalized(static_cast<double>(l.lo) + static_cast<double>(v) * (static_cast<double>(l.hi) - static_cast<double>(l.lo))));
}
float normalizedOf(const md::JNode& n, int param) {
  const PluginInfo* info = infoOf(n.plugin.type);
  if (!info || param < 0 || static_cast<size_t>(param) >= info->params.size() || static_cast<size_t>(param) >= n.plugin.params.size()) return 0;
  const ParamDesc& d = info->params[static_cast<size_t>(param)];
  return static_cast<float>(d.toNormalized(d.clamp(n.plugin.params[static_cast<size_t>(param)])));
}

bool hostDefault(const PluginState& host) {
  using namespace packs::modulation;
  const float mix = static_cast<size_t>(PhMix) < host.params.size() ? host.params[PhMix] : 1.0f;
  const float gain = static_cast<size_t>(PhGain) < host.params.size() ? host.params[PhGain] : 0.0f;
  bool sends = false;
  for (int k = 0; k < 4; ++k) sends = sends || hostValue(host, PhSend0 + k) >= 0.0f;
  return mix == 1.0f && gain == 0.0f && !sends;
}

}  // namespace

// ------------------------------------------------------------------ record
bool parseRecord(const std::string& text, Record& out) {
  out = Record{};
  if (text.empty()) return true;
  Json j;
  if (!jsonParse(text, j) || !j.is(Json::Type::Object)) return false;
  if (const Json* f = j.find("fp"); f && f->is(Json::Type::Array))
    for (const Json& e : f->array) {
      if (!e.is(Json::Type::Object)) continue;
      FrontKnob k;
      k.dev = e.text("d");
      k.type = e.text("t");
      k.param = jsonInt<int>(e.num("p", 0));
      k.name = e.text("n");
      if (!k.dev.empty() && static_cast<int>(out.front.size()) < kFrontMax) out.front.push_back(k);
    }
  if (const Json* f = j.find("snaps"); f && f->is(Json::Type::Array))
    for (const Json& e : f->array) {
      if (!e.is(Json::Type::Object)) continue;
      Snapshot s;
      s.name = e.text("n");
      if (const Json* v = e.find("v"); v && v->is(Json::Type::Array))
        for (const Json& x : v->array) s.values.push_back(x.is(Json::Type::Number) ? static_cast<float>(x.number) : 0.0f);
      out.snaps.push_back(std::move(s));
    }
  if (const Json* f = j.find("pos"); f && f->is(Json::Type::Object))
    for (const auto& [k, v] : f->object)
      if (v.is(Json::Type::Array) && v.array.size() == 2 && v.array[0].is(Json::Type::Number) && v.array[1].is(Json::Type::Number))
        out.pos[k] = {std::clamp(jsonInt<int>(v.array[0].number), 0, 255), std::clamp(jsonInt<int>(v.array[1].number), 0, 255)};
  return true;
}

std::string serializeRecord(const Record& r) {
  if (r.empty()) return "";
  Json j = Json::makeObject();
  if (!r.front.empty()) {
    Json a = Json::makeArray();
    for (const FrontKnob& k : r.front) {
      Json e = Json::makeObject();
      e.object["d"] = str(k.dev);
      if (!k.type.empty()) e.object["t"] = str(k.type);
      e.object["p"] = num(k.param);
      if (!k.name.empty()) e.object["n"] = str(k.name);
      a.array.push_back(std::move(e));
    }
    j.object["fp"] = std::move(a);
  }
  if (!r.snaps.empty()) {
    Json a = Json::makeArray();
    for (const Snapshot& s : r.snaps) {
      Json e = Json::makeObject();
      e.object["n"] = str(s.name);
      Json v = Json::makeArray();
      for (float x : s.values) v.array.push_back(num(static_cast<double>(x)));
      e.object["v"] = std::move(v);
      a.array.push_back(std::move(e));
    }
    j.object["snaps"] = std::move(a);
  }
  if (!r.pos.empty()) {
    Json o = Json::makeObject();
    for (const auto& [k, v] : r.pos) {
      Json p = Json::makeArray();
      p.array.push_back(num(v.first));
      p.array.push_back(num(v.second));
      o.object[k] = std::move(p);
    }
    j.object["pos"] = std::move(o);
  }
  return jsonCompact(j);
}

Record channelRecord(const Song& s, ObjectId channel) {
  Record r;
  if (const Channel* c = s.channel(channel)) parseRecord(c->braid, r);
  return r;
}
Record trackRecord(const Song& s, ObjectId track) {
  Record r;
  if (const MixerTrack* m = s.mixerTrack(track)) parseRecord(m->braid, r);
  return r;
}

// ------------------------------------------------------------------ automation
namespace {

bool targets(const Song& s, const std::function<bool(ObjectId, uint32_t)>& hit) {
  for (const auto& c : s.automations)
    if (hit(c.owner, c.index)) return true;
  for (const auto& p : s.patterns)
    for (const auto& l : p.automation)
      if (hit(l.owner, l.index)) return true;
  for (const auto& l : s.links)
    if (hit(l.owner, l.index)) return true;
  for (const auto& l : s.modLinks)
    if (hit(l.owner, l.index)) return true;
  for (const auto& c : s.smooth.controls)
    if (hit(c.owner, c.index)) return true;
  return false;
}

}  // namespace

bool slotAutomated(const Song& s, ObjectId track, int slot) {
  const uint32_t lo = kSlotBase + static_cast<uint32_t>(slot) * kSlotStride, hi = lo + kSlotStride;
  if (targets(s, [&](ObjectId o, uint32_t i) { return o == track && i >= lo && i < hi; })) return true;
  for (const auto& l : s.modLinks)  // a controller in the slot drives something
    if (l.sourceOwner == track && l.sourceSlot == slot) return true;
  return false;
}

std::string removeLeaves(const Song& s, const Board& b, const std::string& key) {
  const int i = b.find(key);
  if (i < 0) return {};
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  if (!dv.track || dv.island() || dv.slot < 0) return {};
  const uint32_t lo = kSlotBase + static_cast<uint32_t>(dv.slot) * kSlotStride, hi = lo + kSlotStride;
  auto hit = [&](ObjectId o, uint32_t x) { return o == b.track && x >= lo && x < hi; };
  bool clips = false;
  for (const auto& c : s.automations) clips = clips || hit(c.owner, c.index);
  for (const auto& p : s.patterns)
    for (const auto& l : p.automation) clips = clips || hit(l.owner, l.index);
  bool midi = false;
  for (const auto& l : s.links) midi = midi || hit(l.owner, l.index);
  if (clips && midi) return "This device has automation and MIDI controller links. They stay in the song and drive nothing.";
  if (clips) return "This device has automation. It stays in the song and drives nothing.";
  if (midi) return "This device has MIDI controller links. They stay in the song and drive nothing.";
  return {};
}

bool channelAutomated(const Song& s, ObjectId channel) {
  if (targets(s, [&](ObjectId o, uint32_t i) { return o == channel && i >= kChannelPluginBase && i < kNoteFxBase; })) return true;
  for (const auto& l : s.modLinks)
    if (l.sourceOwner == channel && l.sourceSlot == -1) return true;
  return false;
}

std::vector<ObjectId> trackUsers(const Song& s, ObjectId track) {
  std::vector<ObjectId> v;
  const ObjectId master = s.masterId();
  for (const Channel& c : s.channels) {
    const ObjectId t = c.mixerTrack != kNoId && s.mixerTrack(c.mixerTrack) ? c.mixerTrack : master;
    if (t == track) v.push_back(c.id);
  }
  return v;
}

// ------------------------------------------------------------------ straight chains
bool straightChain(const md::JGraph& g, std::vector<uint32_t>* order) {
  std::vector<uint32_t> seq;
  uint32_t cur = md::kJInputs;
  std::set<uint32_t> seen;
  size_t used = 0;
  for (;;) {
    const md::JLink* next = nullptr;
    int outs = 0;
    for (const md::JLink& l : g.links) {
      if (hostSide(l)) continue;
      if (l.kind != md::JKind::Audio || l.src != cur) continue;
      ++outs;
      next = &l;
    }
    if (outs != 1 || next->sp != 0 || next->dp != 0 || next->gain != 1.0f) return false;
    ++used;
    if (next->dst == md::kJOutputs) break;
    const md::JNode* n = g.node(next->dst);
    if (!n || !seen.insert(n->id).second || n->mode == md::JMode::Mute) return false;
    if (kindOf(n->plugin.type) != DevKind::Effect) return false;
    seq.push_back(n->id);
    cur = n->id;
  }
  // Every other cable: only the host's sidechain into a module's sidechain input.
  for (const md::JLink& l : g.links) {
    if (hostSide(l) && l.dp == 1 && l.gain == 1.0f && seen.count(l.dst)) {
      ++used;
      continue;
    }
  }
  if (used != g.links.size() || seq.size() != g.nodes.size()) return false;
  if (order) *order = seq;
  return true;
}

// ------------------------------------------------------------------ the working graph
namespace {

struct Org {
  int slot = -1;        // where the node came from (-1: new, or the channel)
  uint32_t node = 0;    // its id in that slot's island (0: the slot's own plugin)
  bool fixed = false;   // must come back as it was, at its slot (automated, sends, or a sealed Junction)
};

struct FpRef {
  uint32_t node = 0;  // W node (0: a host parameter of an island, see hp)
  int param = 0;      // the node's parameter
  int hp = -1;        // a host parameter that is not an exposure (a macro): kept only with its island
  int island = -1;    // the island's origin slot of that macro
  FrontKnob knob;
};

struct Work {
  md::JGraph g;
  bool fx = true;
  std::map<uint32_t, Org> org;
  std::map<int, float> hostVals;    // host parameter values (exposures, macros) by W host index
  std::map<int, int> hostIsland;    // W host index -> origin island slot
  std::map<int, PluginState> islandHost;  // origin island slot -> its host state (macros, mix, output)
  std::set<int> automatedIslands;   // origin islands whose host parameters are automated: keep their numbers
  std::vector<FpRef> fp;
  Record rec;
  std::map<uint32_t, std::string> oldKey;  // W node -> its board key before the edit
  std::vector<int> fixedSlots;      // plain fixed parts (their W node is in fixedNode)
  std::map<int, uint32_t> fixedNode;
  // Track zone: the slots the parts came from (plain: node; island: its slot).
  std::map<int, std::vector<uint32_t>> islandMembers;
  std::map<int, uint64_t> uid;      // origin slot -> EffectSlot::uid (runtimes follow)
  std::map<int, EffectSlot> before;  // origin slot -> the slot as it was
  ObjectId owner = kNoId;
};

uint32_t freshId(md::JGraph& g, uint32_t want) {
  if (want >= md::kJFirstId && !g.node(want)) {
    g.next = std::max(g.next, want + 1);
    return want;
  }
  return g.next++;
}

int freeHost(const Work& w) {
  using namespace packs::modulation;
  for (int k = 0; k < kPatchMaps; ++k) {
    const int hp = PhMap0 + k;
    if (w.hostVals.count(hp)) continue;
    bool used = false;
    for (const md::JLink& l : w.g.links) used = used || (hostParam(l) && l.sp == hp);
    if (!used) return hp;
  }
  return -1;
}

// Reads the track's slots into one fx graph, in signal order. Fails (why) on data it cannot read.
bool readTrack(const Song& s, const MixerTrack& t, Work& w, std::string& why) {
  w.fx = true;
  w.owner = t.id;
  w.g = md::JGraph{};
  parseRecord(t.braid, w.rec);
  struct Out {
    uint32_t src;
    int sp;
    float gain;
  };
  std::vector<Out> prev = {{md::kJInputs, 0, 1.0f}};
  // Automated islands first, so their host parameter numbers never move.
  std::vector<int> order;
  for (int k = 0; k < static_cast<int>(t.slots.size()); ++k) order.push_back(k);
  std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
    const bool ia = isJunctionType(t.slots[static_cast<size_t>(a)].plugin.type) && slotAutomated(s, t.id, a);
    const bool ib = isJunctionType(t.slots[static_cast<size_t>(b)].plugin.type) && slotAutomated(s, t.id, b);
    return ia > ib;
  });
  // Ids: islands' own ids first (the running instances follow their ids), then plain slots.
  std::map<int, std::map<uint32_t, uint32_t>> idOf;
  std::map<int, md::JGraph> islands;
  for (int k : order) {
    const EffectSlot& es = t.slots[static_cast<size_t>(k)];
    if (es.plugin.type != "gl.patcherfx") continue;
    md::JGraph ig = md::junctionOf(es.plugin);
    for (const md::JNode& n : ig.nodes) {
      md::JNode c = n;
      c.id = freshId(w.g, n.id);
      idOf[k][n.id] = c.id;
    }
    islands[k] = std::move(ig);
  }
  for (int k = 0; k < static_cast<int>(t.slots.size()); ++k) {
    const EffectSlot& es = t.slots[static_cast<size_t>(k)];
    if (es.plugin.empty()) continue;
    w.uid[k] = es.uid;
    w.before[k] = es;
    const bool automated = slotAutomated(s, t.id, k);
    const PluginInfo* info = infoOf(es.plugin.type);
    if (es.plugin.type == "gl.patcherfx") {
      md::JGraph& ig = islands[k];
      bool sealed = !hostDefault(es.plugin) || !es.enabled || es.mix < 0.999f;
      for (const md::JLink& l : ig.links) sealed = sealed || (l.kind == md::JKind::Audio && l.dst == md::kJOutputs && l.dp != 0);
      if (!md::isJunction3(es.plugin.data) && !es.plugin.data.empty()) sealed = true;  // an FL patch keeps its own runtime
      if (sealed) {  // kept whole, as one fixed part
        const uint32_t id = w.g.next++;
        md::JNode n;
        n.id = id;
        n.plugin = es.plugin;
        w.g.nodes.push_back(n);
        w.org[id] = {k, 0, true};
        w.fixedSlots.push_back(k);
        w.fixedNode[k] = id;
        w.oldKey[id] = slotKey(k);
        for (const Out& o : prev) w.g.links.push_back(audioLink(o.src, o.sp, id, 0, o.gain));
        prev = {{id, 0, 1.0f}};
        continue;
      }
      if (automated) w.automatedIslands.insert(k);
      w.islandHost[k] = es.plugin;
      std::map<int, int> hpMap;  // island host index -> W host index
      for (const md::JNode& n : ig.nodes) {
        md::JNode c = n;
        c.id = idOf[k][n.id];
        w.g.nodes.push_back(c);
        w.org[c.id] = {k, n.id, false};
        w.oldKey[c.id] = nodeKey(slotKey(k), n.id);
        w.islandMembers[k].push_back(c.id);
      }
      std::vector<Out> outs;
      bool passthrough = false;
      for (const md::JLink& l : ig.links) {
        md::JLink c = l;
        if (l.kind == md::JKind::Audio && l.dst == md::kJOutputs) {
          if (l.src == md::kJInputs) {  // input straight to output: the previous outputs carry on
            if (l.sp == 0) passthrough = true;
            for (const Out& o : prev) outs.push_back({o.src, o.sp, o.gain * l.gain});
            continue;
          }
          outs.push_back({idOf[k][l.src], l.sp, l.gain});
          continue;
        }
        if (l.dst != md::kJOutputs) c.dst = idOf[k].count(l.dst) ? idOf[k][l.dst] : l.dst;
        if (l.src == md::kJInputs) {
          if (l.kind == md::JKind::Audio && l.sp == 0) {  // from the previous part
            for (const Out& o : prev) w.g.links.push_back(audioLink(o.src, o.sp, c.dst, l.dp, o.gain * l.gain));
            continue;
          }
          if (l.kind == md::JKind::Param) {
            auto it = hpMap.find(l.sp);
            if (it == hpMap.end()) {
              int hp = l.sp;
              if (w.hostVals.count(hp) && w.hostIsland[hp] != k) hp = freeHost(w);
              if (hp < 0) {
                why = "Too many Front panel knobs and macros in one place.";
                return false;
              }
              it = hpMap.emplace(l.sp, hp).first;
              w.hostVals[hp] = hostValue(es.plugin, l.sp);
              w.hostIsland[hp] = k;
            }
            c.sp = it->second;
          }
        } else {
          c.src = idOf[k].count(l.src) ? idOf[k][l.src] : l.src;
        }
        w.g.links.push_back(c);
      }
      (void)passthrough;
      for (const md::JControl& ctl : ig.controls)
        if (auto it = hpMap.find(ctl.param); it != hpMap.end()) w.g.controls.push_back({it->second, ctl.name});
      // Host parameters on the Panel with no cable yet keep their values too.
      for (const md::JControl& ctl : ig.controls)
        if (!hpMap.count(ctl.param) && !w.hostVals.count(ctl.param)) {
          w.hostVals[ctl.param] = hostValue(es.plugin, ctl.param);
          w.hostIsland[ctl.param] = k;
          w.g.controls.push_back(ctl);
        }
      prev = outs;
      continue;
    }
    // A plain slot.
    const uint32_t id = w.g.next++;
    md::JNode n;
    n.id = id;
    n.plugin = es.plugin;
    n.mode = es.enabled ? md::JMode::On : md::JMode::Bypass;
    n.mix = es.mix >= 0.999f ? 1.0f : es.mix;  // the mixer blends below 0.999 only
    bool fixed = automated || es.plugin.type == "gl.patcher";
    if (info) {
      fixed = fixed || !info->sendParams.empty() || info->kind != PluginKind::Effect;
      if (info->sideInParam >= 0 && static_cast<size_t>(info->sideInParam) < es.plugin.params.size() &&
          std::lround(es.plugin.params[static_cast<size_t>(info->sideInParam)]) >= 0)
        fixed = true;  // J-45: it reads another track's sidechain
    } else {
      fixed = true;
    }
    if (es.plugin.type == "gl.send" || es.plugin.type == "gl.bussend" || es.plugin.type == "gl.busreturn") fixed = true;
    w.g.nodes.push_back(n);
    w.org[id] = {k, 0, fixed};
    w.oldKey[id] = slotKey(k);
    if (fixed) {
      w.fixedSlots.push_back(k);
      w.fixedNode[k] = id;
    }
    for (const Out& o : prev) w.g.links.push_back(audioLink(o.src, o.sp, id, 0, o.gain));
    w.g.links.push_back(audioLink(md::kJInputs, 1, id, 1));  // the track's sidechain, as the mixer passes it
    prev = {{id, 0, 1.0f}};
  }
  for (const Out& o : prev) w.g.links.push_back(audioLink(o.src, o.sp, md::kJOutputs, 0, o.gain));
  return true;
}

// The channel's instrument as an instrument-host graph.
bool readChannel(const Channel& c, Work& w, std::string& why) {
  (void)why;
  w.fx = false;
  w.owner = c.id;
  w.g = md::JGraph{};
  parseRecord(c.braid, w.rec);
  if (c.plugin.type == "gl.patcher") {
    w.g = md::junctionOf(c.plugin);
    w.islandHost[-1] = c.plugin;
    for (const md::JNode& n : w.g.nodes) {
      w.org[n.id] = {-1, n.id, false};
      w.oldKey[n.id] = nodeKey("ch", n.id);
      w.islandMembers[-1].push_back(n.id);
    }
    for (const md::JLink& l : w.g.links)
      if (hostParam(l)) {
        w.hostVals[l.sp] = hostValue(c.plugin, l.sp);
        w.hostIsland[l.sp] = -1;
      }
    for (const md::JControl& ctl : w.g.controls)
      if (!w.hostVals.count(ctl.param)) {
        w.hostVals[ctl.param] = hostValue(c.plugin, ctl.param);
        w.hostIsland[ctl.param] = -1;
      }
    return true;
  }
  if (c.plugin.empty()) return true;
  md::JNode n;
  n.id = w.g.next++;
  n.plugin = c.plugin;
  w.g.nodes.push_back(n);
  w.org[n.id] = {-1, 0, false};
  w.oldKey[n.id] = "ch";
  w.g.links.push_back(notesLink(md::kJInputs, 0, n.id));
  w.g.links.push_back(audioLink(n.id, 0, md::kJOutputs, 0));
  return true;
}

// Front panel knobs of a record in W terms (before an edit).
void readFront(const Song& s, Work& w, bool channel) {
  (void)s;
  for (const FrontKnob& k : w.rec.front) {
    FpRef r;
    r.knob = k;
    std::string owner;
    uint32_t nn = 0;
    splitKey(k.dev, owner, nn);
    if (channel) {
      if (owner != "ch") continue;
      if (w.islandHost.count(-1)) {  // a Junction: the host parameter
        r.hp = k.param, r.island = -1;
        for (const md::JLink& l : w.g.links)
          if (hostParam(l) && l.sp == k.param && w.g.node(l.dst)) r.node = l.dst, r.param = l.dp, r.hp = -1;
      } else {
        for (const auto& [id, o] : w.org)
          if (o.slot == -1 && o.node == 0) r.node = id, r.param = k.param;
      }
    } else {
      const int slot = slotOfKey(owner);
      if (slot < 0) continue;
      if (w.islandHost.count(slot)) {
        // The W host index this island's parameter became (the island's own number unless it moved).
        int hp = -1;
        for (const auto& [h, isl] : w.hostIsland)
          if (isl == slot && (h == k.param || hp < 0)) hp = h == k.param ? h : hp;
        r.hp = hp >= 0 ? hp : k.param, r.island = slot;
        for (const md::JLink& l : w.g.links)
          if (hostParam(l) && l.sp == r.hp && w.g.node(l.dst) && w.org[l.dst].slot == slot) r.node = l.dst, r.param = l.dp, r.hp = -1;
      } else {
        for (const auto& [id, o] : w.org)
          if (o.slot == slot && o.node == 0) r.node = id, r.param = k.param;
      }
    }
    w.fp.push_back(r);
  }
  // Exposures that exist only for the Front panel come off before the edit (the node keeps the
  // value the host parameter gives it); they are put back where the node lands in a Junction.
  for (const FpRef& r : w.fp) {
    if (!r.node) continue;
    for (size_t i = 0; i < w.g.links.size(); ++i) {
      const md::JLink& l = w.g.links[i];
      if (!hostParam(l) || l.dst != r.node || l.dp != r.param) continue;
      if (md::JNode* n = w.g.node(r.node); n && static_cast<size_t>(r.param) < n->plugin.params.size())
        n->plugin.params[static_cast<size_t>(r.param)] = drivenValue(*n, l, w.hostVals[l.sp]);
      const int hp = l.sp;
      w.g.links.erase(w.g.links.begin() + static_cast<long>(i));
      bool still = false;
      for (const md::JLink& o : w.g.links) still = still || (hostParam(o) && o.sp == hp);
      if (!still) {
        w.hostVals.erase(hp);
        w.hostIsland.erase(hp);
        w.g.controls.erase(std::remove_if(w.g.controls.begin(), w.g.controls.end(), [&](const md::JControl& c) { return c.param == hp; }),
                           w.g.controls.end());
      }
      break;
    }
  }
}

// ------------------------------------------------------------------ partition (fx host)
struct Part {
  std::vector<uint32_t> nodes;  // plain: one node
  bool island = false;
  int home = -1;                // the slot it came from (its uid follows it)
  bool fixed = false;
  int slot = -1;                // assigned
  md::JGraph graph;             // island
  PluginState host;
};

// Audio reachability from `from` (W ids incl. host in/out), avoiding `skip`.
bool reachesOut(const md::JGraph& g, uint32_t from, uint32_t skip) {
  std::vector<uint32_t> todo{from};
  std::set<uint32_t> seen;
  while (!todo.empty()) {
    const uint32_t at = todo.back();
    todo.pop_back();
    if (at == md::kJOutputs) return true;
    if (!seen.insert(at).second) continue;
    for (const md::JLink& l : g.links)
      if (l.kind == md::JKind::Audio && l.src == at && l.dst != skip && !hostSide(l)) todo.push_back(l.dst);
  }
  return false;
}
std::set<uint32_t> reachSet(const md::JGraph& g, uint32_t from, uint32_t skip) {
  std::vector<uint32_t> todo{from};
  std::set<uint32_t> seen;
  while (!todo.empty()) {
    const uint32_t at = todo.back();
    todo.pop_back();
    if (at == skip || at == md::kJOutputs || !seen.insert(at).second) continue;
    for (const md::JLink& l : g.links)
      if (l.kind == md::JKind::Audio && l.src == at && !hostSide(l)) todo.push_back(l.dst);
  }
  seen.erase(from);
  return seen;
}

// A node that may stand as a plain slot when the chain reaches it through `in` alone.
bool plainAble(const Work& w, const md::JNode& n) {
  if (n.mode == md::JMode::Mute || kindOf(n.plugin.type) != DevKind::Effect) return false;
  const PluginInfo* info = infoOf(n.plugin.type);
  if (!info || !info->sendParams.empty()) return false;
  for (const md::JLink& l : w.g.links) {
    if (l.kind == md::JKind::Param && (l.dst == n.id || l.src == n.id)) return false;
    if (l.kind == md::JKind::Audio && l.src == n.id && l.sp != 0) return false;
    if (l.kind == md::JKind::Audio && l.dst == n.id && l.dp == 1 && !(hostSide(l) && l.gain == 1.0f)) return false;
  }
  return true;
}

std::vector<uint32_t> mainInputs(const md::JGraph& g, uint32_t id, std::vector<const md::JLink*>* links = nullptr) {
  std::vector<uint32_t> v;
  for (const md::JLink& l : g.links)
    if (l.kind == md::JKind::Audio && l.dst == id && l.dp == 0) {
      v.push_back(l.src);
      if (links) links->push_back(&l);
    }
  return v;
}
std::vector<const md::JLink*> mainOutputs(const md::JGraph& g, uint32_t id) {
  std::vector<const md::JLink*> v;
  for (const md::JLink& l : g.links)
    if (l.kind == md::JKind::Audio && l.src == id && !hostSide(l)) v.push_back(&l);
  return v;
}

std::vector<Part> partition(Work& w, bool forceIsland) {
  std::vector<Part> parts;
  std::set<uint32_t> placed;
  const std::vector<char> fb = md::jFeedbackLinks(w.g);
  uint32_t cur = md::kJInputs;
  auto isFixed = [&](uint32_t id) { return w.org.count(id) && w.org[id].fixed; };
  for (int guard = 0; guard < 4 * md::kJMaxNodes + 8; ++guard) {
    const auto outs = mainOutputs(w.g, cur);
    if (outs.empty()) break;
    if (outs.size() == 1 && outs[0]->dst == md::kJOutputs && outs[0]->sp == 0 && outs[0]->gain == 1.0f) break;
    if (!forceIsland && outs.size() == 1 && outs[0]->sp == 0 && outs[0]->dp == 0 && outs[0]->gain == 1.0f) {
      const md::JNode* n = w.g.node(outs[0]->dst);
      if (n && !placed.count(n->id) && mainInputs(w.g, n->id).size() == 1 && (plainAble(w, *n) || isFixed(n->id))) {
        Part p;
        p.nodes = {n->id};
        parts.push_back(p);
        placed.insert(n->id);
        cur = n->id;
        continue;
      }
    }
    // A branched region: up to the nearest node every path from here passes (or the output).
    std::set<uint32_t> region;
    uint32_t cut = md::kJOutputs;
    std::vector<uint32_t> cands;
    {
      std::set<uint32_t> r = reachSet(w.g, cur, 0);
      for (uint32_t id : r)
        if (!placed.count(id)) cands.push_back(id);
    }
    // Closest first: by how many nodes are reachable before them.
    std::stable_sort(cands.begin(), cands.end(), [&](uint32_t a, uint32_t b) { return reachSet(w.g, cur, a).size() < reachSet(w.g, cur, b).size(); });
    for (uint32_t m : cands) {
      if (forceIsland) break;
      if (reachesOut(w.g, cur, m)) continue;  // a path goes around it
      const std::set<uint32_t> before = reachSet(w.g, cur, m);
      bool ok = true;
      for (uint32_t s : mainInputs(w.g, m)) ok = ok && (s == cur || before.count(s));
      const md::JNode* mn = w.g.node(m);
      std::vector<const md::JLink*> inl;
      mainInputs(w.g, m, &inl);
      for (const md::JLink* l : inl) ok = ok && l->sp == 0;
      ok = ok && mn && (plainAble(w, *mn) || isFixed(m));
      // A feedback cable from beyond m back into the region keeps m inside.
      for (size_t k = 0; k < w.g.links.size() && ok; ++k)
        if (fb[k] && before.count(w.g.links[k].dst) && !before.count(w.g.links[k].src)) ok = false;
      if (!ok) continue;
      cut = m;
      region = before;
      break;
    }
    if (cut == md::kJOutputs) region = reachSet(w.g, cur, md::kJOutputs);
    Part p;
    p.island = true;
    for (uint32_t id : region)
      if (!placed.count(id)) p.nodes.push_back(id), placed.insert(id);
    p.graph.next = 0;
    // The region's input comes from `cur` (an earlier part, or the host).
    p.home = -1;
    parts.push_back(p);
    // Mark the part's source for building: stored on the part as the node before it.
    parts.back().slot = static_cast<int>(cur);  // (temporary: the source node id; slots are assigned later)
    if (cut == md::kJOutputs) break;
    Part q;
    q.nodes = {cut};
    parts.push_back(q);
    placed.insert(cut);
    cur = cut;
  }
  // Nodes off the path (modulators, unconnected devices): with the part their cables reach, else a
  // part of their own at the end.
  for (const md::JNode& n : w.g.nodes) {
    if (placed.count(n.id)) continue;
    int at = -1;
    for (const md::JLink& l : w.g.links) {
      const uint32_t other = l.src == n.id ? l.dst : l.dst == n.id ? l.src : 0;
      if (!other) continue;
      for (size_t k = 0; k < parts.size() && at < 0; ++k)
        if (std::find(parts[k].nodes.begin(), parts[k].nodes.end(), other) != parts[k].nodes.end()) at = static_cast<int>(k);
    }
    if (at < 0) {
      Part p;
      p.island = true;
      p.nodes = {n.id};
      p.slot = -1000;  // passthrough island: the previous part's output carries on
      parts.push_back(p);
    } else {
      parts[static_cast<size_t>(at)].nodes.push_back(n.id);
      parts[static_cast<size_t>(at)].island = true;
    }
    placed.insert(n.id);
  }
  // A forced wrap: everything is one island.
  if (forceIsland && parts.size() > 1) {
    Part all;
    all.island = true;
    for (const Part& p : parts) all.nodes.insert(all.nodes.end(), p.nodes.begin(), p.nodes.end());
    parts = {all};
  }
  // Cables between parts other than the chain: the parts between merge.
  for (bool again = true; again;) {
    again = false;
    std::map<uint32_t, int> partOf;
    for (size_t k = 0; k < parts.size(); ++k)
      for (uint32_t id : parts[k].nodes) partOf[id] = static_cast<int>(k);
    for (size_t li = 0; li < w.g.links.size() && !again; ++li) {
      const md::JLink& l = w.g.links[li];
      if (l.src == md::kJInputs || l.dst == md::kJOutputs) {
        if (hostParam(l) && partOf.count(l.dst) && !parts[static_cast<size_t>(partOf[l.dst])].island && !isFixed(l.dst)) {
          parts[static_cast<size_t>(partOf[l.dst])].island = true;  // a host parameter drives it: inside a Junction
          again = true;
        }
        continue;
      }
      if (!partOf.count(l.src) || !partOf.count(l.dst)) continue;
      const int a = partOf[l.src], b = partOf[l.dst];
      if (a == b) continue;
      // The chain itself: a part's main output into the next part's main input.
      const bool chain = l.kind == md::JKind::Audio && l.sp == 0 && l.dp == 0 && !fb[li] && b > a;
      if (chain) {
        bool adjacent = true;
        for (int k = a + 1; k < b; ++k) adjacent = adjacent && parts[static_cast<size_t>(k)].slot == -1000;
        if (adjacent) continue;
        // A dry lane round one island: from the node that feeds the island to the node after it.
        // The island carries it (its input straight to its output).
        int between = -1, count = 0;
        for (int k = a + 1; k < b; ++k)
          if (parts[static_cast<size_t>(k)].slot != -1000) between = k, ++count;
        if (count == 1 && parts[static_cast<size_t>(between)].island && parts[static_cast<size_t>(between)].slot == static_cast<int>(l.src) &&
            !parts[static_cast<size_t>(b)].island && parts[static_cast<size_t>(b)].nodes.size() == 1 && parts[static_cast<size_t>(b)].nodes[0] == l.dst &&
            parts[static_cast<size_t>(a)].nodes.back() == l.src)
          continue;
      }
      const int lo = std::min(a, b), hi = std::max(a, b);
      Part m;
      m.island = true;
      for (int k = lo; k <= hi; ++k) m.nodes.insert(m.nodes.end(), parts[static_cast<size_t>(k)].nodes.begin(), parts[static_cast<size_t>(k)].nodes.end());
      m.slot = parts[static_cast<size_t>(lo)].island ? parts[static_cast<size_t>(lo)].slot : -2;
      parts.erase(parts.begin() + lo, parts.begin() + hi + 1);
      parts.insert(parts.begin() + lo, m);
      again = true;
    }
  }
  // Homes: a plain part keeps its slot's; an island the slot of the island most of it came from.
  for (Part& p : parts) {
    if (!p.island) {
      const Org& o = w.org[p.nodes[0]];
      p.home = o.slot;
      p.fixed = o.fixed;
    } else {
      std::map<int, int> votes;
      for (uint32_t id : p.nodes)
        if (w.org.count(id) && w.org[id].node && w.org[id].slot >= 0) ++votes[w.org[id].slot];
      int best = -1, bestN = 0;
      for (const auto& [sl, n] : votes)
        if (n > bestN) best = sl, bestN = n;
      if (best < 0)  // a new island: the first plain slot it took in
        for (uint32_t id : p.nodes)
          if (w.org.count(id) && w.org[id].slot >= 0 && best < 0) best = w.org[id].slot;
      p.home = best;
      for (uint32_t id : p.nodes) p.fixed = p.fixed || isFixed(id);
    }
  }
  return parts;
}

// Builds an island's graph from its W nodes. `src`: the W node whose output feeds the island's
// input (kJInputs for the host).
md::JGraph buildIsland(Work& w, const std::vector<uint32_t>& nodes, const std::set<uint32_t>& inputs, const std::set<uint32_t>& outputsTo,
                       std::map<int, float>& hostVals) {
  md::JGraph g;
  std::set<uint32_t> in(nodes.begin(), nodes.end());
  for (uint32_t id : nodes)
    if (const md::JNode* n = w.g.node(id)) g.nodes.push_back(*n);
  for (const md::JLink& l : w.g.links) {
    const bool sIn = in.count(l.src) > 0, dIn = in.count(l.dst) > 0;
    md::JLink c = l;
    if (sIn && dIn) {
      g.links.push_back(c);
    } else if (dIn && (inputs.count(l.src) || l.src == md::kJInputs)) {
      if (hostParam(l)) {
        hostVals[l.sp] = w.hostVals.count(l.sp) ? w.hostVals[l.sp] : 0.0f;
      } else if (!hostSide(l)) {
        c.src = md::kJInputs;
        c.sp = 0;
      }
      g.links.push_back(c);
    } else if (sIn && (outputsTo.count(l.dst) || l.dst == md::kJOutputs) && l.kind == md::JKind::Audio) {
      c.dst = md::kJOutputs;
      c.dp = 0;
      g.links.push_back(c);
    }
  }
  // Input straight to output (a dry lane): a cable from the source to the next part.
  for (const md::JLink& l : w.g.links)
    if (l.kind == md::JKind::Audio && !hostSide(l) && (inputs.count(l.src) || l.src == md::kJInputs) && (outputsTo.count(l.dst) || l.dst == md::kJOutputs) &&
        !in.count(l.src) && !in.count(l.dst) && !(inputs.count(l.src) && in.empty() && false))
      g.links.push_back(audioLink(md::kJInputs, 0, md::kJOutputs, 0, l.gain));
  for (const md::JControl& c : w.g.controls) {
    bool used = false;
    for (const md::JLink& l : g.links) used = used || (hostParam(l) && l.sp == c.param);
    if (used) g.controls.push_back(c);
  }
  g.next = md::kJFirstId;
  for (const md::JNode& n : g.nodes) g.next = std::max(g.next, n.id + 1);
  md::jAutoArrange(g);
  return g;
}

}  // namespace

// ------------------------------------------------------------------ derive
int Board::find(const std::string& key) const {
  for (size_t i = 0; i < devs.size(); ++i)
    if (devs[i].key == key) return static_cast<int>(i);
  return -1;
}

namespace {

std::string devName(const md::JNode& n) {
  if (!n.name.empty()) return n.name;
  const PluginInfo* p = infoOf(n.plugin.type);
  return p ? p->name : n.plugin.type;
}
std::string pluginName(const PluginState& ps) {
  const PluginInfo* p = infoOf(ps.type);
  return p ? p->name : ps.type;
}

}  // namespace

Board derive(const Song& s, ObjectId channel, ObjectId track) {
  Board b;
  b.channel = channel;
  b.track = track;
  const Channel* ch = s.channel(channel);
  const MixerTrack* mt = s.mixerTrack(track);
  struct Src {
    int dev;
    int port;
    float gain;
  };
  std::vector<Src> prev;
  // The channel zone.
  if (ch) {
    Dev notes;
    notes.key = "notes";
    notes.kind = DevKind::Notes;
    notes.name = "Notes";
    b.devs.push_back(notes);
    if (ch->plugin.type == "gl.patcher") {
      const md::JGraph g = md::junctionOf(ch->plugin);
      std::map<uint32_t, int> at;
      for (const md::JNode& n : g.nodes) {
        Dev d;
        d.key = nodeKey("ch", n.id);
        d.kind = kindOf(n.plugin.type);
        d.node = n.id;
        d.type = n.plugin.type;
        d.name = devName(n);
        d.mode = n.mode;
        d.mix = n.mix;
        at[n.id] = static_cast<int>(b.devs.size());
        b.devs.push_back(d);
      }
      const std::vector<char> fb = md::jFeedbackLinks(g);
      for (size_t k = 0; k < g.links.size(); ++k) {
        const md::JLink& l = g.links[k];
        if (l.dst == md::kJOutputs) {
          if (at.count(l.src) && l.dp == 0) prev.push_back({at[l.src], l.sp, l.gain});
          continue;
        }
        if (!at.count(l.dst)) continue;
        Cable c;
        c.kind = l.kind;
        c.from = l.src == md::kJInputs ? (l.kind == md::JKind::Notes ? 0 : -1) : at.count(l.src) ? at[l.src] : -1;
        if (c.from < 0) continue;  // host parameters: Front panel, not cables
        c.to = at[l.dst];
        c.fromPort = l.sp, c.toPort = l.dp, c.gain = l.gain, c.lo = l.lo, c.hi = l.hi, c.feedback = fb[k] != 0;
        c.graph = -1, c.link = static_cast<int>(k);
        b.cables.push_back(c);
      }
    } else if (!ch->plugin.empty()) {
      Dev d;
      d.key = "ch";
      d.kind = DevKind::Instrument;
      d.type = ch->plugin.type;
      d.name = pluginName(ch->plugin);
      b.devs.push_back(d);
      Cable c;
      c.kind = md::JKind::Notes;
      c.from = 0, c.to = 1;
      b.cables.push_back(c);
      prev.push_back({1, 0, 1.0f});
    }
  } else if (mt) {
    Dev in;
    in.key = "in";
    in.kind = DevKind::Notes;
    in.name = "Track in";
    in.track = true;
    b.devs.push_back(in);
    prev.push_back({0, 0, 1.0f});
  }
  // The track zone.
  if (mt) {
    for (const ObjectId u : trackUsers(s, track))
      if (u != channel) b.alsoFedBy.push_back(u);
    const int myIdx = s.mixerIndex(track);
    for (size_t i = 0; i < s.mixer.size(); ++i)
      for (const Send& sd : s.mixer[i].sends)
        if (sd.to == track && sd.sidechain) b.sidechainFrom.push_back(mixerTrackName(s, i));
    (void)myIdx;
    for (int k = 0; k < static_cast<int>(mt->slots.size()); ++k) {
      const EffectSlot& es = mt->slots[static_cast<size_t>(k)];
      if (es.plugin.empty()) continue;
      if (es.plugin.type == "gl.patcherfx" && md::isJunction3(es.plugin.data)) {
        ++b.islands;
        const md::JGraph g = md::junctionOf(es.plugin);
        std::map<uint32_t, int> at;
        for (const md::JNode& n : g.nodes) {
          Dev d;
          d.key = nodeKey(slotKey(k), n.id);
          d.kind = kindOf(n.plugin.type);
          d.track = true;
          d.slot = k;
          d.node = n.id;
          d.type = n.plugin.type;
          d.name = devName(n);
          d.mode = n.mode;
          d.mix = n.mix;
          at[n.id] = static_cast<int>(b.devs.size());
          b.devs.push_back(d);
        }
        std::vector<Src> outs;
        const std::vector<char> fb = md::jFeedbackLinks(g);
        for (size_t li = 0; li < g.links.size(); ++li) {
          const md::JLink& l = g.links[li];
          if (l.kind == md::JKind::Audio && l.dst == md::kJOutputs) {
            if (l.dp != 0) continue;
            if (l.src == md::kJInputs)
              for (const Src& p : prev) outs.push_back({p.dev, p.port, p.gain * l.gain});
            else if (at.count(l.src))
              outs.push_back({at[l.src], l.sp, l.gain});
            continue;
          }
          if (!at.count(l.dst)) continue;
          if (l.src == md::kJInputs) {
            if (l.kind != md::JKind::Audio || l.sp != 0) continue;  // sidechain and host parameters show elsewhere
            for (const Src& p : prev) {
              Cable c;
              c.from = p.dev, c.fromPort = p.port, c.to = at[l.dst], c.toPort = l.dp, c.gain = p.gain * l.gain;
              c.graph = k, c.link = static_cast<int>(li);
              b.cables.push_back(c);
            }
            continue;
          }
          if (!at.count(l.src)) continue;
          Cable c;
          c.kind = l.kind;
          c.from = at[l.src], c.fromPort = l.sp, c.to = at[l.dst], c.toPort = l.dp;
          c.gain = l.gain, c.lo = l.lo, c.hi = l.hi, c.feedback = fb[li] != 0;
          c.graph = k, c.link = static_cast<int>(li);
          b.cables.push_back(c);
        }
        prev = outs;
        continue;
      }
      ++b.plain;
      Dev d;
      d.key = slotKey(k);
      d.kind = es.plugin.type == "gl.patcherfx" ? DevKind::Effect : kindOf(es.plugin.type);
      d.track = true;
      d.slot = k;
      d.type = es.plugin.type;
      d.name = pluginName(es.plugin);
      d.mode = es.enabled ? md::JMode::On : md::JMode::Bypass;
      d.mix = es.mix;
      const int me = static_cast<int>(b.devs.size());
      b.devs.push_back(d);
      for (const Src& p : prev) {
        Cable c;
        c.from = p.dev, c.fromPort = p.port, c.to = me, c.gain = p.gain;
        b.cables.push_back(c);
      }
      prev = {{me, 0, 1.0f}};
    }
  }
  Dev out;
  out.key = "out";
  out.kind = DevKind::Out;
  out.name = "Out";
  out.track = mt != nullptr;
  const int oi = static_cast<int>(b.devs.size());
  b.devs.push_back(out);
  for (const Src& p : prev) {
    Cable c;
    c.from = p.dev, c.fromPort = p.port, c.to = oi, c.gain = p.gain;
    b.cables.push_back(c);
  }
  const Record cr = channelRecord(s, channel), tr = trackRecord(s, track);
  layout(b, ch ? &cr : nullptr, mt ? &tr : nullptr);
  return b;
}

namespace {
// K-509: the column a hand placement gets: never across the seam.
int ownSide(const Board& b, const Dev& d, bool bothZones, int col) {
  if (!bothZones || b.seamCol <= 0) return col;
  return d.track || d.kind == DevKind::Out ? std::max(col, b.seamCol) : std::min(col, b.seamCol - 1);
}
}  // namespace

void layout(Board& b, const Record* channelRec, const Record* trackRec) {
  const size_t N = b.devs.size();
  std::vector<int> col(N, 0);
  // Longest path over audio and notes cables (feedback cables do not count); modulators sit in
  // the column of their first target.
  for (size_t pass = 0; pass <= N; ++pass) {
    bool moved = false;
    for (const Cable& c : b.cables) {
      if (c.feedback || c.kind == md::JKind::Param || c.from < 0 || c.to < 0) continue;
      if (col[static_cast<size_t>(c.to)] < col[static_cast<size_t>(c.from)] + 1) col[static_cast<size_t>(c.to)] = col[static_cast<size_t>(c.from)] + 1, moved = true;
    }
    if (!moved) break;
  }
  // The seam: every track device right of every channel device.
  int chMax = -1, trMin = 1 << 20;
  for (size_t i = 0; i < N; ++i) {
    const Dev& d = b.devs[i];
    if (d.kind == DevKind::Out) continue;
    if (d.track) trMin = std::min(trMin, col[i]);
    else chMax = std::max(chMax, col[i]);
  }
  if (trMin != (1 << 20) && trMin <= chMax) {
    const int shift = chMax + 1 - trMin;
    for (size_t i = 0; i < N; ++i)
      if (b.devs[i].track || b.devs[i].kind == DevKind::Out) col[i] += shift;
  }
  // Modulators without audio inputs: the column before their first target.
  for (size_t i = 0; i < N; ++i) {
    if (b.devs[i].kind != DevKind::Modulator) continue;
    bool audioIn = false;
    for (const Cable& c : b.cables) audioIn = audioIn || (c.to == static_cast<int>(i) && c.kind == md::JKind::Audio);
    if (audioIn) continue;
    for (const Cable& c : b.cables)
      if (c.from == static_cast<int>(i) && c.kind == md::JKind::Param) {
        col[i] = col[static_cast<size_t>(c.to)];
        break;
      }
  }
  int outCol = 0;
  for (size_t i = 0; i < N; ++i)
    if (b.devs[i].kind != DevKind::Out) outCol = std::max(outCol, col[i] + 1);
  for (size_t i = 0; i < N; ++i)
    if (b.devs[i].kind == DevKind::Out) col[i] = outCol;
  b.seamCol = trMin == (1 << 20) ? outCol : (trMin <= chMax ? chMax + 1 : trMin);
  // Rows: stack each column, centred on the tallest one (modulators above the audio cards).
  std::map<int, std::vector<size_t>> byCol;
  for (size_t i = 0; i < N; ++i) byCol[col[i]].push_back(i);
  size_t tallest = 1;
  for (auto& [c, v] : byCol) {
    std::stable_sort(v.begin(), v.end(), [&](size_t a, size_t bb) {
      const bool ma = b.devs[a].kind == DevKind::Modulator, mb = b.devs[bb].kind == DevKind::Modulator;
      return ma > mb;
    });
    tallest = std::max(tallest, v.size());
  }
  for (auto& [c, v] : byCol) {
    const int top = static_cast<int>((tallest - v.size()) / 2);
    for (size_t k = 0; k < v.size(); ++k) {
      Dev& d = b.devs[v[k]];
      d.col = c;
      d.row = top + static_cast<int>(k);
      d.placed = false;
    }
  }
  // Hand placements.
  for (Dev& d : b.devs) {
    const Record* r = d.track || d.kind == DevKind::Out ? trackRec : channelRec;
    if (!r) continue;
    auto it = r->pos.find(d.key);
    if (it == r->pos.end()) continue;
    d.col = it->second.first, d.row = it->second.second, d.placed = true;
    // K-509: never across the seam (a card past it would show a device where its audio doesn't run).
    d.col = ownSide(b, d, channelRec && trackRec, d.col);
  }
  // K-631: one card per place. A card another one would cover (songs saved before drops were refused have
  // them) goes to the next free place below; only the picture moves, the saved placement stays as it is.
  std::set<std::pair<int, int>> used;
  for (const Dev& d : b.devs)
    if (!d.placed) used.insert({d.col, d.row});
  std::vector<Dev*> covered;
  for (Dev& d : b.devs)
    if (d.placed && !used.insert({d.col, d.row}).second) covered.push_back(&d);
  for (Dev* d : covered)
    while (!used.insert({d->col, d->row}).second) ++d->row;
  b.cols = 1, b.rows = 1;
  for (const Dev& d : b.devs) b.cols = std::max(b.cols, d.col + 1), b.rows = std::max(b.rows, d.row + 1);
}

// ------------------------------------------------------------------ commit
namespace {

bool hasNode(const Part& p, uint32_t id) { return std::find(p.nodes.begin(), p.nodes.end(), id) != p.nodes.end(); }

// Writes a track's work graph back as slots (one undo step together with the caller's group).
// The undo step's name for the edit running now (each public edit names itself: "Add device", "Wire", ...).
const char* gStep = "Edit device chain";
struct Step {
  const char* was;
  explicit Step(const char* name) : was(gStep) { gStep = name; }
  ~Step() { gStep = was; }
  Step(const Step&) = delete;
  Step& operator=(const Step&) = delete;
};

bool commitTrack(Document& d, Work& w, bool forceIsland, Result& res, uint32_t focus, int forceFrom = -1) {
  const MixerTrack* mt = d.song().mixerTrack(w.owner);
  if (!mt) {
    res.why = "The mixer track is gone.";
    return false;
  }
  std::vector<Part> parts = partition(w, forceIsland);
  // Passthrough islands made of loose nodes (slot -1000): fine as islands; their input is the
  // previous part's output, carried on.
  // Slot budget: more parts than slots pack the tail into one island.
  while (static_cast<int>(parts.size()) > kMaxEffectSlots) {  // K-525: up to 50 slots
    Part& a = parts[parts.size() - 2];
    const Part& bpart = parts.back();
    if (bpart.fixed || a.fixed) {
      res.why = "There is no room for another device on this track.";
      return false;
    }
    a.nodes.insert(a.nodes.end(), bpart.nodes.begin(), bpart.nodes.end());
    a.island = true;
    parts.pop_back();
  }
  // Assign slots: fixed parts at their slot, the others at their own slot when it fits, else the
  // first free place after the previous part.
  const int n = static_cast<int>(parts.size());
  (void)forceFrom;
  int place = 0;
  for (int i = 0; i < n; ++i) {
    Part& p = parts[static_cast<size_t>(i)];
    int hiLimit = kMaxEffectSlots - (n - i);
    for (int j = i + 1; j < n; ++j)
      if (parts[static_cast<size_t>(j)].fixed) {
        hiLimit = std::min(hiLimit, parts[static_cast<size_t>(j)].home - (j - i));
        break;
      }
    if (p.fixed) {
      if (p.home < place || p.home > hiLimit || p.island != (w.islandHost.count(p.home) > 0 && !w.fixedNode.count(p.home))) {
        // A fixed island must stay an island at home with all its nodes; a fixed plain part plain.
        if (!(p.home >= place && p.home <= hiLimit)) {
          res.why = "An automated device would have to move: remove its automation first.";
          return false;
        }
      }
      p.slot = p.home;
    } else if (p.home >= place && p.home <= hiLimit) {
      p.slot = p.home;
    } else {
      p.slot = std::max(place, 0);
      if (p.slot > hiLimit) {
        res.why = "There is no room for another device on this track.";
        return false;
      }
    }
    place = p.slot + 1;
  }
  // Automated parts: a plain one stays plain with its device; an automated island keeps every
  // device it had (others may join it).
  for (const Part& p : parts) {
    if (!p.fixed) continue;
    for (uint32_t id : p.nodes) {
      const Org& o = w.org[id];
      if (o.fixed && o.node == 0 && (p.island || p.slot != o.slot)) {
        res.why = "An automated or routed device can't go into a branch: remove its automation first.";
        return false;
      }
    }
  }
  for (int isl : w.automatedIslands) {
    const Part* home = nullptr;
    for (const Part& p : parts)
      if (p.island && p.slot == isl) home = &p;
    bool all = home != nullptr;
    for (uint32_t id : w.islandMembers[isl]) all = all && home && hasNode(*home, id);
    if (!all) {
      res.why = "This Junction's knobs are automated: it stays one device.";
      return false;
    }
  }
  // Build the slots.
  std::vector<EffectSlot> slots(static_cast<size_t>(kMaxEffectSlots));
  std::map<uint32_t, std::string> newKey;
  std::map<int, std::map<int, float>> islandVals;
  std::set<uint32_t> prevOuts = {md::kJInputs};
  for (size_t i = 0; i < parts.size(); ++i) {
    Part& p = parts[i];
    EffectSlot es;
    if (!p.island) {
      const md::JNode* nd = w.g.node(p.nodes[0]);
      const Org& o = w.org[p.nodes[0]];
      if (o.fixed && w.before.count(o.slot)) {
        es = w.before[o.slot];
      } else {
        es.plugin = nd->plugin;
        es.enabled = nd->mode == md::JMode::On;
        es.mix = nd->mix;
        if (o.slot >= 0 && w.uid.count(o.slot)) es.uid = w.uid[o.slot];
      }
      newKey[p.nodes[0]] = slotKey(p.slot);
      prevOuts = {p.nodes[0]};
    } else {
      // Its inputs: the previous part's output nodes (or the host); its outputs go to the next part.
      std::set<uint32_t> nextIns = {md::kJOutputs};
      if (i + 1 < parts.size())
        for (uint32_t id : parts[i + 1].nodes) nextIns.insert(id);
      std::set<uint32_t> ins = prevOuts;
      std::map<int, float> vals;
      md::JGraph g = buildIsland(w, p.nodes, ins, nextIns, vals);
      // Front panel exposures for knobs on its devices.
      PluginState host = p.home >= 0 && w.islandHost.count(p.home) ? w.islandHost[p.home] : defaultPluginState("gl.patcherfx");
      for (const auto& [hp, v] : vals)
        if (static_cast<size_t>(hp) < host.params.size()) host.params[static_cast<size_t>(hp)] = v;
      for (FpRef& r : w.fp) {
        if (!r.node || !hasNode(p, r.node)) continue;
        const md::JNode* nd = g.node(r.node);
        if (!nd) continue;
        const float v = normalizedOf(*nd, r.param);
        const int hp = md::jExpose(g, r.node, r.param, r.knob.name.empty() ? devName(*nd) : r.knob.name);
        if (hp >= 0 && static_cast<size_t>(hp) < host.params.size()) host.params[static_cast<size_t>(hp)] = v;
        r.knob.dev = slotKey(p.slot);
        r.knob.type = "gl.patcherfx";
        r.knob.param = hp;
        if (hp < 0) r.knob.dev.clear();
      }
      host.data = md::serializeJunction(g);
      es.plugin = host;
      es.enabled = true;
      es.mix = 1.0f;
      if (p.home >= 0 && p.home == p.slot && w.islandHost.count(p.home) && w.uid.count(p.home)) es.uid = w.uid[p.home];
      for (uint32_t id : p.nodes) newKey[id] = nodeKey(slotKey(p.slot), id);
      // Its output nodes feed the next part.
      prevOuts.clear();
      for (const md::JLink& l : w.g.links)
        if (hasNode(p, l.src) && nextIns.count(l.dst) && l.kind == md::JKind::Audio) prevOuts.insert(l.src);
      for (const md::JLink& l : w.g.links)  // a dry lane through the island
        if (ins.count(l.src) && nextIns.count(l.dst) && l.kind == md::JKind::Audio) prevOuts.insert(l.src);
      if (prevOuts.empty()) prevOuts = ins;  // loose devices: the input carries on
    }
    if (p.slot >= 0 && p.slot < kMaxEffectSlots) slots[static_cast<size_t>(p.slot)] = es;
  }
  // Front panel knobs on plain devices and island macros.
  Record rec = w.rec;
  rec.front.clear();
  for (FpRef& r : w.fp) {
    if (r.node) {
      bool island = false;
      for (const Part& p : parts)
        if (hasNode(p, r.node)) island = p.island;
      if (!island) {
        for (const Part& p : parts)
          if (hasNode(p, r.node)) r.knob.dev = slotKey(p.slot), r.knob.param = r.param;
        if (const md::JNode* nd = w.g.node(r.node)) r.knob.type = nd->plugin.type;
      }
    } else if (r.hp >= 0) {
      std::string dev;
      for (const Part& p : parts)
        if (p.island && p.home == r.island) dev = slotKey(p.slot);
      r.knob.dev = dev;
      r.knob.param = r.hp;
    } else {
      r.knob.dev.clear();
    }
    if (!r.knob.dev.empty()) rec.front.push_back(r.knob);
  }
  // Positions follow their devices.
  std::map<std::string, std::pair<int, int>> pos;
  for (const auto& [k, v] : rec.pos) {
    bool moved = false;
    for (const auto& [id, old] : w.oldKey)
      if (old == k && newKey.count(id)) pos[newKey[id]] = v, moved = true;
    if (!moved && (k == "out" || k == "in")) pos[k] = v;
  }
  rec.pos = pos;
  if (focus && newKey.count(focus)) res.key = newKey[focus];
  const std::string recText = serializeRecord(rec);
  // Slots that do not change keep everything (their runtime too).
  d.editMixerTrack(w.owner, gStep, [&](MixerTrack& t) {
    for (int k = 0; k < kMaxEffectSlots; ++k) {
      const EffectSlot& want = slots[static_cast<size_t>(k)];
      if (static_cast<size_t>(k) >= t.slots.size()) {
        if (want.plugin.empty()) continue;
        t.slots.resize(static_cast<size_t>(k) + 1);  // K-525: the list grows (and is trimmed again after the edit)
      }
      if (t.slots[static_cast<size_t>(k)] == want) continue;
      t.slots[static_cast<size_t>(k)] = want;
    }
    t.braid = recText;
  });
  res.ok = true;
  return true;
}

// Writes the channel's work graph back: one instrument stays plain, anything more is a Junction.
bool commitChannel(Document& d, Work& w, Result& res, uint32_t focus) {
  const Channel* c = d.song().channel(w.owner);
  if (!c) {
    res.why = "The channel is gone.";
    return false;
  }
  const md::JGraph& g = w.g;
  bool plain = g.nodes.size() == 1 && g.controls.empty() && g.links.size() == 2 && kindOf(g.nodes[0].plugin.type) == DevKind::Instrument &&
               g.nodes[0].mode == md::JMode::On && g.nodes[0].mix == 1.0f;
  if (plain) {
    const uint32_t id = g.nodes[0].id;
    bool notesIn = false, audioOut = false;
    for (const md::JLink& l : g.links) {
      notesIn = notesIn || (l.kind == md::JKind::Notes && l.src == md::kJInputs && l.dst == id && l.sp == 0);
      audioOut = audioOut || (l.kind == md::JKind::Audio && l.src == id && l.dst == md::kJOutputs && l.sp == 0 && l.dp == 0 && l.gain == 1.0f);
    }
    plain = notesIn && audioOut;
    for (const FpRef& r : w.fp) plain = plain && (r.node == id || r.node == 0);
    if (plain && w.islandHost.count(-1) && !hostDefault(w.islandHost[-1])) plain = false;
  }
  if (!plain && g.nodes.empty()) plain = true;  // nothing left: an empty instrument slot
  if (w.islandHost.count(-1) && channelAutomated(d.song(), w.owner) && plain) plain = false;  // its host parameters are automated
  PluginState ps;
  Record rec = w.rec;
  rec.front.clear();
  std::map<uint32_t, std::string> newKey;
  if (plain) {
    if (!g.nodes.empty()) {
      ps = g.nodes[0].plugin;
      newKey[g.nodes[0].id] = "ch";
    }
    for (FpRef& r : w.fp)
      if (r.node && !g.nodes.empty() && r.node == g.nodes[0].id) {
        r.knob.dev = "ch", r.knob.type = ps.type, r.knob.param = r.param;
        rec.front.push_back(r.knob);
      }
  } else {
    if (!w.islandHost.count(-1) && channelAutomated(d.song(), w.owner)) {
      res.why = "The instrument is automated: remove its automation first.";
      return false;
    }
    md::JGraph out = g;
    ps = w.islandHost.count(-1) ? w.islandHost[-1] : defaultPluginState("gl.patcher");
    for (const auto& [hp, v] : w.hostVals)
      if (static_cast<size_t>(hp) < ps.params.size()) ps.params[static_cast<size_t>(hp)] = v;
    for (FpRef& r : w.fp) {
      if (r.node) {
        const md::JNode* nd = out.node(r.node);
        if (!nd) continue;
        const float v = normalizedOf(*nd, r.param);
        const int hp = md::jExpose(out, r.node, r.param, r.knob.name.empty() ? devName(*nd) : r.knob.name);
        if (hp < 0) continue;
        if (static_cast<size_t>(hp) < ps.params.size()) ps.params[static_cast<size_t>(hp)] = v;
        r.knob.dev = "ch", r.knob.type = "gl.patcher", r.knob.param = hp;
      } else if (r.hp >= 0) {
        r.knob.dev = "ch", r.knob.type = "gl.patcher", r.knob.param = r.hp;
      } else {
        continue;
      }
      rec.front.push_back(r.knob);
    }
    if (w.islandHost.empty()) md::jAutoArrange(out);
    ps.data = md::serializeJunction(out);
    for (const md::JNode& n : out.nodes) newKey[n.id] = nodeKey("ch", n.id);
  }
  std::map<std::string, std::pair<int, int>> pos;
  for (const auto& [k, v] : rec.pos) {
    bool moved = false;
    for (const auto& [id, old] : w.oldKey)
      if (old == k && newKey.count(id)) pos[newKey[id]] = v, moved = true;
    if (!moved && k == "notes") pos[k] = v;
  }
  rec.pos = pos;
  if (focus && newKey.count(focus)) res.key = newKey[focus];
  const std::string recText = serializeRecord(rec);
  d.editChannel(w.owner, gStep, [&](Channel& ch) {
    if (!(ch.plugin == ps)) ch.plugin = ps;
    ch.braid = recText;
  });
  res.ok = true;
  return true;
}

// Where a board device lives in a work graph.
uint32_t workNode(const Work& w, const std::string& key) {
  for (const auto& [id, k] : w.oldKey)
    if (k == key) return id;
  return 0;
}

struct Zone {
  bool track = false;
  Work w;
};

bool openTrack(const Document& d, ObjectId track, Work& w, Result& r) {
  const MixerTrack* mt = d.song().mixerTrack(track);
  if (!mt) {
    r.why = "No mixer track.";
    return false;
  }
  if (!readTrack(d.song(), *mt, w, r.why)) return false;
  readFront(d.song(), w, false);
  return true;
}
bool openChannel(const Document& d, ObjectId channel, Work& w, Result& r) {
  const Channel* c = d.song().channel(channel);
  if (!c) {
    r.why = "No channel.";
    return false;
  }
  if (!readChannel(*c, w, r.why)) return false;
  readFront(d.song(), w, true);
  return true;
}

// Runs an edit on one zone as one undo step.
Result editZone(Document& d, const Board& b, bool track, const std::function<bool(Work&, Result&, uint32_t& focus)>& fn, bool forceIsland = false) {
  Result r;
  Work w;
  if (track ? !openTrack(d, b.track, w, r) : !openChannel(d, b.channel, w, r)) return r;
  uint32_t focus = 0;
  if (!fn(w, r, focus)) return r;
  d.beginGroup(gStep);
  const bool ok = track ? commitTrack(d, w, forceIsland, r, focus) : commitChannel(d, w, r, focus);
  if (ok) {
    d.endGroup();
  } else {
    d.cancelGroup();
  }
  return r;
}

bool devTrackZone(const Board& b, const std::string& key) {
  const int i = b.find(key);
  return i >= 0 && b.devs[static_cast<size_t>(i)].track;
}

// Inserts W node `x` after `after` (its main outputs move to x), or before the output when 0.
void insertAfter(md::JGraph& g, uint32_t after, uint32_t x) {
  if (after == 0) {
    for (md::JLink& l : g.links)
      if (l.kind == md::JKind::Audio && l.dst == md::kJOutputs && l.dp == 0) l.dst = x;
    bool any = false;
    for (const md::JLink& l : g.links) any = any || (l.dst == x);
    if (!any) g.links.push_back(audioLink(md::kJInputs, 0, x, 0));
    g.links.push_back(audioLink(x, 0, md::kJOutputs, 0));
    return;
  }
  for (md::JLink& l : g.links)
    if (l.kind == md::JKind::Audio && l.src == after && l.sp == 0) l.src = x;
  g.links.push_back(audioLink(after, 0, x, 0));
}

// Takes W node `id` out of a graph: its inputs join its outputs (the chain closes over the gap;
// an instrument's notes and audio end with it).
void liftNode(Work& w, uint32_t id, bool generator) {
  std::vector<md::JLink> ins, outs;
  for (const md::JLink& l : w.g.links) {
    if (l.kind == md::JKind::Audio && l.dst == id && l.dp == 0) ins.push_back(l);
    if (l.kind == md::JKind::Audio && l.src == id && l.sp == 0) outs.push_back(l);
    if (l.kind == md::JKind::Notes && l.dst == id) ins.push_back(l);
    if (l.kind == md::JKind::Notes && l.src == id) outs.push_back(l);
  }
  md::jRemoveNode(w.g, id);
  if (generator) return;
  for (const md::JLink& a : ins)
    for (const md::JLink& o : outs) {
      if (a.kind != o.kind) continue;
      md::JLink l = a;
      l.dst = o.dst, l.dp = o.dp, l.gain = a.gain * o.gain;
      bool dup = false;
      for (const md::JLink& e : w.g.links) dup = dup || (e.kind == l.kind && e.src == l.src && e.sp == l.sp && e.dst == l.dst && e.dp == l.dp);
      if (!dup) w.g.links.push_back(l);
    }
}

}  // namespace

// ------------------------------------------------------------------ edits
Result addDevice(Document& d, const Board& b, const std::string& type, const std::string& after, int cable) {
  const Step step("Add device");
  const PluginInfo* info = infoOf(type);
  Result bad;
  if (!info) {
    bad.why = "Unknown plugin.";
    return bad;
  }
  if (info->kind == PluginKind::Generator) return split(d, b, "", Split::Layers, type);
  bool track = b.track != kNoId;
  std::string afterKey = after;
  if (cable >= 0 && static_cast<size_t>(cable) < b.cables.size()) {
    const Cable& c = b.cables[static_cast<size_t>(cable)];
    const Dev& to = b.devs[static_cast<size_t>(c.to)];
    const Dev& from = b.devs[static_cast<size_t>(c.from)];
    track = to.track || to.kind == DevKind::Out;
    if (track && !from.track && !b.alsoFedBy.empty()) track = false;  // the seam of a shared track: this channel only
    afterKey = from.kind == DevKind::Notes ? std::string() : from.key;
    if (track && !from.track) afterKey = "@start";
  } else if (!after.empty()) {
    track = devTrackZone(b, after) || after == "out";
  }
  if (!track && b.channel == kNoId) {
    bad.why = "No channel here.";
    return bad;
  }
  if (info->kind == PluginKind::NoteFx && track) {
    bad.why = "Note effects go before the instrument.";
    return bad;
  }
  return editZone(d, b, track, [&](Work& w, Result& r, uint32_t& focus) {
    const uint32_t x = md::jAddNode(w.g, defaultPluginState(type), 0, 0);
    if (!x) {
      r.why = "The chain is full.";
      return false;
    }
    focus = x;
    w.org[x] = {};
    if (info->kind == PluginKind::NoteFx) {  // before the instruments
      for (md::JLink& l : w.g.links)
        if (l.kind == md::JKind::Notes && l.src == md::kJInputs) l.src = x;
      w.g.links.push_back(notesLink(md::kJInputs, 0, x));
      return true;
    }
    if (isModulatorType(type)) return true;  // unwired: it waits for its cables
    if (cable >= 0 && static_cast<size_t>(cable) < b.cables.size()) {
      const Cable& c = b.cables[static_cast<size_t>(cable)];
      const Dev& from = b.devs[static_cast<size_t>(c.from)];
      const Dev& to = b.devs[static_cast<size_t>(c.to)];
      const uint32_t s = from.kind == DevKind::Notes ? md::kJInputs : workNode(w, from.key);
      const uint32_t t = to.kind == DevKind::Out ? md::kJOutputs : workNode(w, to.key);
      if (afterKey == "@start" || (track && !from.track)) {  // the start of the track zone
        for (md::JLink& l : w.g.links)
          if (l.kind == md::JKind::Audio && l.src == md::kJInputs && l.sp == 0) l.src = x;
        w.g.links.push_back(audioLink(md::kJInputs, 0, x, 0));
        return true;
      }
      if (!track && to.track) {  // the channel's end
        insertAfter(w.g, 0, x);
        return true;
      }
      for (size_t i = 0; i < w.g.links.size(); ++i) {
        md::JLink& l = w.g.links[i];
        if (l.kind == md::JKind::Audio && l.src == s && (t == 0 || l.dst == t) && l.sp == c.fromPort && !hostSide(l)) {
          const md::JLink old = l;
          l.dst = x;
          l.dp = 0;
          w.g.links.push_back(audioLink(x, 0, old.dst, old.dp));
          return true;
        }
      }
      insertAfter(w.g, s == md::kJInputs ? 0 : s, x);
      return true;
    }
    const uint32_t a = afterKey.empty() || afterKey == "out" ? 0 : workNode(w, afterKey);
    if (!track && a == 0) {  // the channel zone's end: after its instruments
      for (md::JLink& l : w.g.links)
        if (l.kind == md::JKind::Audio && l.dst == md::kJOutputs) l.dst = x;
      w.g.links.push_back(audioLink(x, 0, md::kJOutputs, 0));
      return true;
    }
    insertAfter(w.g, a, x);
    if (track) w.g.links.push_back(audioLink(md::kJInputs, 1, x, 1));
    return true;
  });
}

Result removeDevice(Document& d, const Board& b, const std::string& key) {
  const Step step("Remove device");
  const int i = b.find(key);
  Result bad;
  if (i < 0 || key == "notes" || key == "out" || key == "in") {
    bad.why = "That card can't be removed.";
    return bad;
  }
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  const bool track = dv.track;
  // K-491: a fixed part (automated, a send or bus device, a sidechain reader, a sealed Junction, an
  // installed plugin) is a whole mixer slot of its own, at its own place: it goes the way the row
  // removes it (the slot empties, the chain closes over it, its controller links and Smart Controls
  // go with it), and its card's record entries go too. One undo step.
  if (track && !dv.island()) {
    Work w;
    Result r;
    if (!openTrack(d, b.track, w, r)) return r;
    const uint32_t id = workNode(w, key);
    if (id && w.org[id].fixed) {
      const int slot = w.org[id].slot;
      Record rec = trackRecord(d.song(), b.track);
      for (size_t k = rec.front.size(); k-- > 0;)
        if (rec.front[k].dev == key) {
          rec.front.erase(rec.front.begin() + static_cast<std::ptrdiff_t>(k));
          for (Snapshot& s : rec.snaps)
            if (k < s.values.size()) s.values.erase(s.values.begin() + static_cast<std::ptrdiff_t>(k));
        }
      rec.pos.erase(key);
      const std::string recText = serializeRecord(rec);
      d.beginGroup(gStep);
      const bool ok = d.setSlotPlugin(b.track, slot, "");
      if (ok) d.editMixerTrack(b.track, gStep, [&](MixerTrack& t) { t.braid = recText; });
      if (ok) {
        d.endGroup();
        r.ok = true;
      } else {
        d.cancelGroup();
        r.why = "That device is gone.";
      }
      return r;
    }
  }
  return editZone(d, b, track, [&](Work& w, Result& r, uint32_t&) {
    const uint32_t id = workNode(w, key);
    if (!id) {
      r.why = "That device is gone.";
      return false;
    }
    if (w.org[id].fixed) {  // (a whole fixed slot goes above; never moved through the graph)
      r.why = "That card can't be removed.";
      return false;
    }
    liftNode(w, id, kindOf(b.devs[static_cast<size_t>(i)].type) == DevKind::Instrument);
    w.fp.erase(std::remove_if(w.fp.begin(), w.fp.end(), [&](const FpRef& f) { return f.node == id; }), w.fp.end());
    return true;
  });
}

Result setMode(Document& d, const Board& b, const std::string& key, md::JMode mode) {
  const Step step(mode == md::JMode::On ? "Turn device on" : mode == md::JMode::Mute ? "Mute device" : "Bypass device");
  const int i = b.find(key);
  Result r;
  if (i < 0) {
    r.why = "That device is gone.";
    return r;
  }
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  if (dv.kind == DevKind::Notes || dv.kind == DevKind::Out) {
    r.why = "That card has no bypass.";
    return r;
  }
  // A plain slot bypasses in place (its slot's switch); muting it, or any device inside a
  // Junction, is a graph edit.
  if (dv.track && !dv.island() && mode != md::JMode::Mute) {
    d.editMixerTrack(b.track, mode == md::JMode::On ? "Turn device on" : mode == md::JMode::Mute ? "Mute device" : "Bypass device",
                     [&](MixerTrack& t) { t.slots[static_cast<size_t>(dv.slot)].enabled = mode == md::JMode::On; });
    r.ok = true;
    r.key = key;
    return r;
  }
  if (!dv.track && !dv.island()) {
    r.why = "The instrument can't be bypassed: mute the channel instead.";
    return r;
  }
  return editZone(d, b, dv.track, [&](Work& w, Result& rr, uint32_t& focus) {
    const uint32_t id = workNode(w, key);
    md::JNode* n = w.g.node(id);
    if (!n) {
      rr.why = "That device is gone.";
      return false;
    }
    n->mode = mode;
    focus = id;
    return true;
  });
}

Result setMix(Document& d, const Board& b, const std::string& key, float mix, uint64_t mergeKey) {
  const Step step("Device mix");
  const int i = b.find(key);
  Result r;
  if (i < 0) {
    r.why = "That device is gone.";
    return r;
  }
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  mix = std::clamp(mix, 0.0f, 1.0f);
  if (dv.track && !dv.island()) {
    d.editMixerTrack(b.track, "Device mix", [&](MixerTrack& t) { t.slots[static_cast<size_t>(dv.slot)].mix = mix; }, mergeKey);
    r.ok = true;
    r.key = key;
    return r;
  }
  if (!dv.island()) {
    r.why = "No mix here.";
    return r;
  }
  // Inside a Junction: the node's mix (a value edit, no rebuild).
  const ObjectId owner = dv.track ? b.track : b.channel;
  const PluginState* host = nullptr;
  if (dv.track) {
    if (const MixerTrack* mt = d.song().mixerTrack(owner)) host = &mt->slots[static_cast<size_t>(dv.slot)].plugin;
  } else if (const Channel* c = d.song().channel(owner)) {
    host = &c->plugin;
  }
  if (!host) return r;
  md::JGraph g = md::junctionOf(*host);
  md::JNode* n = g.node(dv.node);
  if (!n) return r;
  n->mix = mix;
  PluginState ns = *host;
  ns.data = md::serializeJunction(g);
  if (dv.track)
    d.editMixerTrack(owner, "Device mix", [&](MixerTrack& t) { t.slots[static_cast<size_t>(dv.slot)].plugin = ns; }, mergeKey);
  else
    d.editChannel(owner, "Device mix", [&](Channel& c) { c.plugin = ns; }, mergeKey);
  r.ok = true;
  r.key = key;
  return r;
}

Result connect(Document& d, const Board& b, const std::string& from, int fromPort, const std::string& to, int toPort, md::JKind kind, float lo, float hi) {
  const Step step("Wire");
  Result r;
  const int fi = b.find(from), ti = b.find(to);
  if (fi < 0 || ti < 0 || fi == ti) {
    r.why = "Pick two different devices.";
    return r;
  }
  const Dev& f = b.devs[static_cast<size_t>(fi)];
  const Dev& t = b.devs[static_cast<size_t>(ti)];
  if (t.kind == DevKind::Notes || f.kind == DevKind::Out) {
    r.why = "Cables run from outputs to inputs.";
    return r;
  }
  const bool fTrack = f.track, tTrack = t.track || t.kind == DevKind::Out;
  if (fTrack != tTrack) {
    if (kind == md::JKind::Param && !fTrack && f.kind == DevKind::Modulator) {  // user pick 2026-11-30: no; offer to move it
      r.why = kWhyMoveModulator;
      return r;
    }
    r.why = "Cables cross between the channel and its mixer track only at the track's input.";
    return r;
  }
  if (kind == md::JKind::Notes && fTrack) {
    r.why = "Notes stay on the channel side.";
    return r;
  }
  return editZone(d, b, fTrack, [&](Work& w, Result& rr, uint32_t& focus) {
    md::JLink l;
    l.kind = kind;
    l.src = f.kind == DevKind::Notes ? md::kJInputs : workNode(w, from);
    l.sp = fromPort;
    l.dst = t.kind == DevKind::Out ? md::kJOutputs : workNode(w, to);
    l.dp = toPort;
    l.lo = lo, l.hi = hi;
    if (!l.src || !l.dst) {
      rr.why = "That device is gone.";
      return false;
    }
    if ((l.src != md::kJInputs && w.org[l.src].fixed) || (l.dst != md::kJOutputs && w.org[l.dst].fixed)) {
      rr.why = "That device is automated or routed: it can't join a branch.";
      return false;
    }
    if (kind == md::JKind::Param) {  // the modulator's own output keeps it from resting the knob's state
      if (const md::JNode* tn = w.g.node(l.dst); tn && toPort >= 0) {
        const PluginInfo* ti2 = infoOf(tn->plugin.type);
        if (!ti2 || static_cast<size_t>(toPort) >= ti2->params.size()) {
          rr.why = "That device has no such parameter.";
          return false;
        }
      }
    }
    std::string why;
    if (!md::jConnect(w.g, l, w.fx, &why)) {
      rr.why = why;
      return false;
    }
    focus = l.dst != md::kJOutputs ? l.dst : l.src;
    return true;
  });
}

Result disconnect(Document& d, const Board& b, int cable) {
  const Step step("Remove cable");
  Result r;
  if (cable < 0 || static_cast<size_t>(cable) >= b.cables.size()) {
    r.why = "No such cable.";
    return r;
  }
  const Cable& c = b.cables[static_cast<size_t>(cable)];
  const Dev& f = b.devs[static_cast<size_t>(c.from)];
  const Dev& t = b.devs[static_cast<size_t>(c.to)];
  const bool track = t.track || (t.kind == DevKind::Out && b.track != kNoId);
  if (f.track != track && f.kind != DevKind::Notes) {
    r.why = "The channel always feeds its mixer track.";
    return r;
  }
  return editZone(d, b, track, [&](Work& w, Result& rr, uint32_t&) {
    const uint32_t s = f.kind == DevKind::Notes ? md::kJInputs : workNode(w, f.key);
    const uint32_t dd = t.kind == DevKind::Out ? md::kJOutputs : workNode(w, t.key);
    const size_t before = w.g.links.size();
    w.g.links.erase(std::remove_if(w.g.links.begin(), w.g.links.end(),
                                   [&](const md::JLink& l) { return l.kind == c.kind && l.src == s && l.dst == dd && l.sp == c.fromPort && l.dp == c.toPort; }),
                    w.g.links.end());
    if (w.g.links.size() == before) {
      rr.why = "That cable is part of the plain row.";
      return false;
    }
    return true;
  });
}

Result split(Document& d, const Board& b, const std::string& key, Split how, const std::string& type) {
  const Step step("Split device");
  Result r;
  if (how == Split::Layers) {
    if (b.channel == kNoId) {
      r.why = "Layers belong to a channel.";
      return r;
    }
    const PluginInfo* li = infoOf(type);
    if (!li || li->kind != PluginKind::Generator) {
      r.why = "Pick an instrument to layer.";
      return r;
    }
    return editZone(d, b, false, [&](Work& w, Result&, uint32_t& focus) {
      const uint32_t x = md::jAddNode(w.g, defaultPluginState(type), 0, 0);
      focus = x;
      w.org[x] = {};
      w.g.links.push_back(notesLink(md::kJInputs, 0, x));
      // Into whatever the existing instruments feed (the channel's effects, or the output).
      std::set<std::pair<uint32_t, int>> dests;
      for (const md::JLink& l : w.g.links)
        if (l.kind == md::JKind::Audio) {
          const md::JNode* sn = w.g.node(l.src);
          if (sn && kindOf(sn->plugin.type) == DevKind::Instrument) dests.insert({l.dst, l.dp});
        }
      if (dests.empty()) dests.insert({md::kJOutputs, 0});
      for (const auto& [dd, dp] : dests) w.g.links.push_back(audioLink(x, 0, dd, dp));
      return true;
    });
  }
  const int i = b.find(key);
  if (i < 0) {
    r.why = "Pick a device first.";
    return r;
  }
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  if (dv.kind != DevKind::Effect) {
    r.why = "Split an effect.";
    return r;
  }
  return editZone(d, b, dv.track, [&](Work& w, Result& rr, uint32_t& focus) {
    const uint32_t id = workNode(w, key);
    if (!id || w.org[id].fixed) {
      rr.why = "That device is automated or routed: it stays in the plain row.";
      return false;
    }
    focus = id;
    // Its main inputs, as they are.
    std::vector<md::JLink> ins;
    for (const md::JLink& l : w.g.links)
      if (l.kind == md::JKind::Audio && l.dst == id && l.dp == 0) ins.push_back(l);
    std::vector<md::JLink> outs;
    for (const md::JLink& l : w.g.links)
      if (l.kind == md::JKind::Audio && l.src == id && l.sp == 0) outs.push_back(l);
    if (how == Split::Copy) {  // a dry lane beside it
      for (const md::JLink& a : ins)
        for (const md::JLink& o : outs) {
          md::JLink l = a;
          l.dst = o.dst, l.dp = o.dp, l.gain = a.gain * o.gain;
          w.g.links.push_back(l);
        }
      return true;
    }
    // Bands: a Band Splitter before it; its bands' sends are the outputs, its main is silent.
    const int bands = how == Split::Bands3 ? 3 : 2;
    PluginState sp = defaultPluginState("gl.splitter");
    const PluginInfo* si = infoOf("gl.splitter");
    if (!si) {
      rr.why = "The Band Splitter is missing.";
      return false;
    }
    auto setByName = [&](const std::string& name, float v) {
      for (size_t k = 0; k < si->params.size(); ++k)
        if (si->params[k].name == name && k < sp.params.size()) sp.params[k] = v;
    };
    setByName("Bands", static_cast<float>(bands - 2));
    // Each band's main level at its lowest (silence): the bands leave by their sends only.
    for (int k = 1; k <= 4; ++k)
      for (size_t q = 0; q < si->params.size(); ++q)
        if (si->params[q].name == "Band " + std::to_string(k) + " level" && q < sp.params.size()) sp.params[q] = static_cast<float>(si->params[q].min);
    if (bands == 2) setByName("Split 1", 1000.0f);
    const uint32_t s = md::jAddNode(w.g, sp, 0, 0);
    w.org[s] = {};
    // Inputs go to the splitter instead.
    for (md::JLink& l : w.g.links)
      if (l.kind == md::JKind::Audio && l.dst == id && l.dp == 0) l.dst = s;
    if (w.fx) w.g.links.push_back(audioLink(md::kJInputs, 1, s, 1));
    const int on = bands == 3 ? 2 : 2;  // the device on band 2 (the middle of three, the upper of two)
    for (int k = 1; k <= bands; ++k) {
      if (k == on) {
        w.g.links.push_back(audioLink(s, k, id, 0));
      } else {
        for (const md::JLink& o : outs) w.g.links.push_back(audioLink(s, k, o.dst, o.dp, o.gain));
      }
    }
    return true;
  });
}

Result moveModulatorToTrack(Document& d, const Board& b, const std::string& modulator, const std::string& to, int toParam, float lo, float hi) {
  const Step step("Move modulator to the track");
  Result r;
  const int mi = b.find(modulator), ti = b.find(to);
  if (mi < 0 || ti < 0 || b.devs[static_cast<size_t>(mi)].track || !b.devs[static_cast<size_t>(ti)].track) {
    r.why = "Pick a channel modulator and a track device.";
    return r;
  }
  const Channel* c = d.song().channel(b.channel);
  if (!c) return r;
  PluginState modState;
  {
    const md::JGraph g = md::junctionOf(c->plugin);
    const md::JNode* n = g.node(b.devs[static_cast<size_t>(mi)].node);
    if (!n) {
      r.why = "That modulator is gone.";
      return r;
    }
    modState = n->plugin;
  }
  d.beginGroup("Move modulator to the track");
  Result a;
  {
    Work w;
    if (!openChannel(d, b.channel, w, a)) {
      d.cancelGroup();
      return a;
    }
    const uint32_t id = workNode(w, modulator);
    md::jRemoveNode(w.g, id);
    if (!commitChannel(d, w, a, 0)) {
      d.cancelGroup();
      return a;
    }
  }
  Result bres;
  {
    Work w;
    if (!openTrack(d, b.track, w, bres)) {
      d.cancelGroup();
      return bres;
    }
    const uint32_t x = md::jAddNode(w.g, modState, 0, 0);
    w.org[x] = {};
    md::JLink l;
    l.kind = md::JKind::Param;
    l.src = x, l.sp = 0, l.dst = workNode(w, to), l.dp = toParam, l.lo = lo, l.hi = hi;
    std::string why;
    if (!l.dst || w.org[l.dst].fixed || !md::jConnect(w.g, l, true, &why)) {
      d.cancelGroup();
      bres.why = why.empty() ? "That device can't take a modulator." : why;
      return bres;
    }
    if (!commitTrack(d, w, false, bres, x)) {
      d.cancelGroup();
      return bres;
    }
  }
  d.endGroup();
  return bres;
}

bool placeCard(Document& d, const Board& b, const std::string& key, int col, int row, uint64_t mergeKey) {
  const int i = b.find(key);
  if (i < 0) return false;
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  col = std::clamp(col, 0, 255), row = std::clamp(row, 0, 255);
  const bool track = dv.track || (dv.kind == DevKind::Out && b.track != kNoId);
  if (track) {
    Record r = trackRecord(d.song(), b.track);
    r.pos[key] = {col, row};
    const std::string t = serializeRecord(r);
    return d.editMixerTrack(b.track, "Move card", [&](MixerTrack& m) { m.braid = t; }, mergeKey);
  }
  if (b.channel == kNoId) return false;
  Record r = channelRecord(d.song(), b.channel);
  r.pos[key] = {col, row};
  const std::string t = serializeRecord(r);
  return d.editChannel(b.channel, "Move card", [&](Channel& c) { c.braid = t; }, mergeKey);
}

// K-509 (#99): the seam is where the audio changes hands, so a card dropped across it moves its
// device there; a hand placement never puts a card on the other side (layout() keeps them apart).
bool crossesSeam(const Board& b, const std::string& key, int col) {
  const int i = b.find(key);
  if (i < 0 || b.channel == kNoId || b.track == kNoId || b.seamCol <= 0) return false;
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  if (dv.kind == DevKind::Notes || dv.kind == DevKind::Out) return false;
  return dv.track ? col < b.seamCol : col >= b.seamCol;
}

bool placeTaken(const Board& b, const std::string& key, int col, int row) {
  const int i = b.find(key);
  if (i < 0 || crossesSeam(b, key, col)) return false;
  col = ownSide(b, b.devs[static_cast<size_t>(i)], b.channel != kNoId && b.track != kNoId, std::clamp(col, 0, 255));
  row = std::clamp(row, 0, 255);
  for (const Dev& o : b.devs)
    if (o.key != key && o.col == col && o.row == row) return true;
  return false;
}

namespace {

// Whether any of a node's host parameters (its exposures in that Junction) is automated or linked.
bool exposureAutomated(const Song& s, const Work& w, uint32_t id, ObjectId owner, bool channel, int slot) {
  for (const md::JLink& l : w.g.links) {
    if (!hostParam(l) || l.dst != id) continue;
    const uint32_t idx = channel ? kChannelPluginBase + static_cast<uint32_t>(l.sp)
                                 : kSlotBase + static_cast<uint32_t>(slot) * kSlotStride + static_cast<uint32_t>(l.sp);
    if (targets(s, [&](ObjectId o, uint32_t x) { return o == owner && x == idx; })) return true;
  }
  return false;
}

// Reads the zone `key` lives in (without the Front panel step) and finds its node.
bool readZoneOf(const Song& s, const Board& b, bool track, Work& w, std::string& why) {
  if (track) {
    const MixerTrack* mt = s.mixerTrack(b.track);
    if (!mt) {
      why = "No mixer track.";
      return false;
    }
    return readTrack(s, *mt, w, why);
  }
  const Channel* c = s.channel(b.channel);
  if (!c) {
    why = "No channel.";
    return false;
  }
  return readChannel(*c, w, why);
}

}  // namespace

std::string seamRefusal(const Song& s, const Board& b, const std::string& key) {
  const int i = b.find(key);
  if (i < 0) return "That device is gone.";
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  switch (dv.kind) {
    case DevKind::Notes:
    case DevKind::Out: return "That card can't be moved there.";
    case DevKind::Instrument: return "Instruments stay on the channel side.";
    case DevKind::NoteFx: return "Note effects go before the instrument.";
    case DevKind::Modulator: return "A modulator stays on its own side: wire it to a device there.";
    case DevKind::Effect: break;
  }
  if (b.channel == kNoId) return "No channel here.";
  if (b.track == kNoId) return "No mixer track.";
  if (!b.alsoFedBy.empty()) return "Other channels share this mixer track: give this channel its own track first.";
  if (!dv.track) {
    const Channel* c = s.channel(b.channel);
    if (!c || c->plugin.empty()) return "No channel.";
  }
  for (const Cable& c : b.cables) {
    if (c.from != i && c.to != i) continue;
    if (c.kind == md::JKind::Param) return "It is wired to a modulator: remove that cable first.";
    if (c.kind == md::JKind::Audio && ((c.to == i && c.toPort != 0) || (c.from == i && c.fromPort != 0)))
      return "It has a sidechain or extra output cable: remove that cable first.";
  }
  Work w;
  std::string why;
  if (!readZoneOf(s, b, dv.track, w, why)) return why;
  const uint32_t id = workNode(w, key);
  if (!id) return "That device is gone.";
  const Org& o = w.org[id];
  if (o.fixed) return "That device is automated or routed: it stays in the plain row.";
  if (exposureAutomated(s, w, id, dv.track ? b.track : b.channel, !dv.track, o.slot)) return "That device's knobs are automated: it stays where it is.";
  return {};
}

namespace {

// The device the moved one goes after in the zone it lands in: the rightmost of that zone's audio
// devices left of the drop column (0: the zone's start, the track's input).
uint32_t seamAnchor(const Board& b, const Work& w, bool track, int col) {
  int best = -1;
  for (size_t k = 0; k < b.devs.size(); ++k) {
    const Dev& o = b.devs[k];
    if (o.track != track || o.col >= col) continue;
    if (o.kind != DevKind::Effect && !(o.kind == DevKind::Instrument && !track)) continue;
    if (best < 0 || o.col > b.devs[static_cast<size_t>(best)].col) best = static_cast<int>(k);
  }
  if (best >= 0) return workNode(w, b.devs[static_cast<size_t>(best)].key);
  if (track) return 0;
  // Left of every channel card: straight after the (last) instrument.
  for (size_t k = b.devs.size(); k-- > 0;)
    if (!b.devs[k].track && b.devs[k].kind == DevKind::Instrument) return workNode(w, b.devs[k].key);
  return 0;
}

}  // namespace

Result dropCard(Document& d, const Board& b, const std::string& key, int col, int row, uint64_t mergeKey) {
  Result r;
  if (!crossesSeam(b, key, col)) {
    if (placeTaken(b, key, col, row)) {
      r.why = kWhyPlaceTaken;
      return r;
    }
    r.ok = placeCard(d, b, key, col, row, mergeKey);
    if (r.ok) r.key = key;
    return r;
  }
  const Dev& dv = b.devs[static_cast<size_t>(b.find(key))];
  const bool toTrack = !dv.track;
  const Step step(toTrack ? "Move device to the mixer track" : "Move device to the channel");
  r.why = seamRefusal(d.song(), b, key);
  if (!r.why.empty()) return r;
  Work from, to;
  if (toTrack ? !openChannel(d, b.channel, from, r) || !openTrack(d, b.track, to, r)
              : !openTrack(d, b.track, from, r) || !openChannel(d, b.channel, to, r))
    return r;
  const uint32_t id = workNode(from, key);
  const md::JNode* src = from.g.node(id);
  if (!src) {
    r.why = "That device is gone.";
    return r;
  }
  md::JNode moving = *src;
  for (const md::JLink& l : from.g.links)  // what its Junction's knobs drive it to now stays its own value
    if (hostParam(l) && l.dst == id && static_cast<size_t>(l.dp) < moving.plugin.params.size())
      moving.plugin.params[static_cast<size_t>(l.dp)] = drivenValue(moving, l, from.hostVals[l.sp]);
  // Its Front panel knobs go with it (their snapshot values too).
  std::vector<FpRef> knobs;
  std::vector<std::vector<std::pair<std::string, float>>> knobSnaps;  // per knob: (snapshot name, value)
  for (size_t k = from.fp.size(); k-- > 0;) {
    if (from.fp[k].node != id) continue;
    std::vector<std::pair<std::string, float>> vals;
    for (size_t q = 0; q < from.rec.front.size(); ++q) {
      if (!(from.rec.front[q] == from.fp[k].knob)) continue;
      for (Snapshot& sn : from.rec.snaps)
        if (q < sn.values.size()) {
          vals.emplace_back(sn.name, sn.values[q]);
          sn.values.erase(sn.values.begin() + static_cast<std::ptrdiff_t>(q));
        }
      from.rec.front.erase(from.rec.front.begin() + static_cast<std::ptrdiff_t>(q));
      break;
    }
    knobs.insert(knobs.begin(), from.fp[k]);
    knobSnaps.insert(knobSnaps.begin(), vals);
    from.fp.erase(from.fp.begin() + static_cast<std::ptrdiff_t>(k));
  }
  liftNode(from, id, false);
  // Into the other zone, after the device left of the drop.
  const uint32_t after = seamAnchor(b, to, toTrack, col);
  const uint32_t x = md::jAddNode(to.g, moving.plugin, 0, 0);
  if (!x) {
    r.why = "The chain is full.";
    return r;
  }
  if (md::JNode* n = to.g.node(x)) n->mode = moving.mode, n->mix = moving.mix;
  to.org[x] = {};
  if (after == 0 && toTrack) {
    for (md::JLink& l : to.g.links)
      if (l.kind == md::JKind::Audio && l.src == md::kJInputs && l.sp == 0) l.src = x;
    to.g.links.push_back(audioLink(md::kJInputs, 0, x, 0));
  } else {
    insertAfter(to.g, after, x);
  }
  if (toTrack) to.g.links.push_back(audioLink(md::kJInputs, 1, x, 1));  // the track's sidechain, as the mixer passes it
  for (size_t k = 0; k < knobs.size(); ++k) {
    FpRef f = knobs[k];
    f.node = x, f.hp = -1, f.island = -1;
    for (Snapshot& sn : to.rec.snaps) {
      float v = normalizedOf(moving, f.param);
      for (const auto& [name, val] : knobSnaps[k])
        if (name == sn.name) v = val;
      while (sn.values.size() < to.rec.front.size()) sn.values.push_back(0);
      sn.values.push_back(v);
    }
    to.rec.front.push_back(f.knob);
    to.fp.push_back(f);
  }
  d.beginGroup(gStep);
  Result a;
  const bool ok = (toTrack ? commitChannel(d, from, a, 0) : commitTrack(d, from, false, a, 0)) &&
                  (toTrack ? commitTrack(d, to, false, r, x) : commitChannel(d, to, r, x));
  if (!ok) {
    d.cancelGroup();
    if (r.why.empty()) r.why = a.why;
    r.ok = false;
    return r;
  }
  d.endGroup();
  return r;
}

bool tidy(Document& d, const Board& b) {
  bool any = false;
  d.beginGroup("Tidy board");
  if (b.track != kNoId) {
    Record r = trackRecord(d.song(), b.track);
    if (!r.pos.empty()) {
      r.pos.clear();
      const std::string t = serializeRecord(r);
      any = d.editMixerTrack(b.track, "Tidy board", [&](MixerTrack& m) { m.braid = t; }) || any;
    }
  }
  if (b.channel != kNoId) {
    Record r = channelRecord(d.song(), b.channel);
    if (!r.pos.empty()) {
      r.pos.clear();
      const std::string t = serializeRecord(r);
      any = d.editChannel(b.channel, "Tidy board", [&](Channel& c) { c.braid = t; }) || any;
    }
  }
  if (any) d.endGroup();
  else d.cancelGroup();
  return any;
}

// ------------------------------------------------------------------ Front panel
namespace {

// The slot of a track knob's device, found again if it moved (same type in another slot); -1: gone.
int knobSlot(const MixerTrack& mt, const FrontKnob& k) {
  const int slot = slotOfKey(k.dev);
  if (slot < 0 || slot >= static_cast<int>(mt.slots.size())) return -1;
  if (k.type.empty() || mt.slots[static_cast<size_t>(slot)].plugin.type == k.type) return slot;
  for (int q = 0; q < static_cast<int>(mt.slots.size()); ++q)
    if (mt.slots[static_cast<size_t>(q)].plugin.type == k.type) return q;
  return -1;
}
// The ParamId of a knob.
bool knobPid(const Song& s, ObjectId channel, ObjectId track, const FrontKnob& k, ParamId& pid) {
  if (k.dev == "ch") {
    const Channel* c = s.channel(channel);
    if (!c || (!k.type.empty() && c->plugin.type != k.type)) return false;
    pid = channelPluginParam(channel, k.param);
    return true;
  }
  const MixerTrack* mt = s.mixerTrack(track);
  const int at = mt ? knobSlot(*mt, k) : -1;
  if (at < 0) return false;
  pid = slotParam(track, at, k.param);
  return true;
}
}  // namespace

namespace {
// The slots of a record's knobs and cards after its track's effects changed places.
void renumber(Record& r, const MixerTrack& before, const std::function<int(int)>& moved) {
  for (FrontKnob& k : r.front)
    if (const int at = knobSlot(before, k); at >= 0) k.dev = "s" + std::to_string(moved(at));
  const auto cells = std::move(r.pos);
  r.pos.clear();
  for (const auto& [key, cell] : cells) {  // "s<slot>" or "s<slot>/<node>"; "out" stays
    const int at = slotOfKey(key);
    const size_t node = key.find('/');
    r.pos[at < 0 ? key : "s" + std::to_string(moved(at)) + (node == std::string::npos ? "" : key.substr(node))] = cell;
  }
}
// A Front panel knob on its way to another track, with its value in each snapshot.
struct CarriedKnob {
  FrontKnob knob;
  std::vector<std::pair<std::string, float>> values;
};
// Takes the knobs and the placed cards of slot `slot` out of the record.
std::vector<CarriedKnob> takeSlot(Record& r, const MixerTrack& before, int slot) {
  std::vector<CarriedKnob> out;
  for (size_t k = 0; k < r.front.size();) {
    if (knobSlot(before, r.front[k]) != slot) {
      ++k;
      continue;
    }
    CarriedKnob c;
    c.knob = r.front[k];
    for (Snapshot& sn : r.snaps)
      if (k < sn.values.size()) {
        c.values.emplace_back(sn.name, sn.values[k]);
        sn.values.erase(sn.values.begin() + static_cast<std::ptrdiff_t>(k));
      }
    r.front.erase(r.front.begin() + static_cast<std::ptrdiff_t>(k));
    out.push_back(std::move(c));
  }
  for (auto it = r.pos.begin(); it != r.pos.end();) it = slotOfKey(it->first) == slot ? r.pos.erase(it) : std::next(it);
  return out;
}
void keep(MixerTrack& t, const Record& was, const Record& now) {
  if (!(now == was)) t.braid = serializeRecord(now);
}
}  // namespace

std::string recordAfterMove(const MixerTrack& before, const std::function<int(int)>& moved) {
  Record r;
  if (before.braid.empty() || !parseRecord(before.braid, r)) return before.braid;
  const Record was = r;
  renumber(r, before, moved);
  return r == was ? before.braid : serializeRecord(r);
}

void dropReplaced(const MixerTrack& before, MixerTrack& after) {
  Record r;
  if (after.braid.empty() || !parseRecord(after.braid, r)) return;
  const Record was = r;
  for (size_t k = 0; k < before.slots.size(); ++k) {
    const std::string& type = before.slots[k].plugin.type;
    if (!type.empty() && (k >= after.slots.size() || after.slots[k].plugin.type != type)) takeSlot(r, before, static_cast<int>(k));
  }
  keep(after, was, r);
}

void recordsAcrossTracks(MixerTrack& from, int fromSlot, MixerTrack& to, int toSlot, bool shift, bool copy) {
  Record a, b;
  if (!parseRecord(from.braid, a) || !parseRecord(to.braid, b)) return;
  const Record wasA = a, wasB = b;
  std::vector<CarriedKnob> knobs;
  if (!copy) knobs = takeSlot(a, from, fromSlot);
  if (shift) renumber(b, to, [&](int slot) { return slot >= toSlot ? slot + 1 : slot; });
  md::JNode moving;
  moving.plugin = from.slots[static_cast<size_t>(fromSlot)].plugin;
  for (CarriedKnob& c : knobs) {
    if (static_cast<int>(b.front.size()) >= kFrontMax) break;  // that Front panel is full
    for (Snapshot& sn : b.snaps) {
      float v = normalizedOf(moving, c.knob.param);
      for (const auto& [name, val] : c.values)
        if (name == sn.name) v = val;
      sn.values.resize(b.front.size(), 0.0f);
      sn.values.push_back(v);
    }
    c.knob.dev = "s" + std::to_string(toSlot);
    b.front.push_back(c.knob);
  }
  keep(from, wasA, a);
  keep(to, wasB, b);
}

namespace {

}  // namespace

std::vector<ShownKnob> frontKnobs(const Song& s, ObjectId channel, ObjectId track) {
  std::vector<ShownKnob> v;
  for (int z = 0; z < 2; ++z) {
    const Record r = z == 0 ? channelRecord(s, channel) : trackRecord(s, track);
    for (size_t i = 0; i < r.front.size(); ++i) {
      ShownKnob k;
      if (!knobPid(s, channel, track, r.front[i], k.pid) || !describeParam(s, k.pid)) continue;
      k.name = r.front[i].name.empty() ? describeParam(s, k.pid)->name : r.front[i].name;
      k.track = z == 1;
      k.index = static_cast<int>(i);
      v.push_back(k);
    }
  }
  return v;
}

Result addFrontKnob(Document& d, const Board& b, const std::string& key, int param, const std::string& name) {
  Result r;
  const int i = b.find(key);
  if (i < 0) {
    r.why = "That device is gone.";
    return r;
  }
  if (static_cast<int>(frontKnobs(d.song(), b.channel, b.track).size()) >= kFrontMax) {
    r.why = "The Front panel is full (16 knobs).";
    return r;
  }
  const Dev& dv = b.devs[static_cast<size_t>(i)];
  FrontKnob k;
  k.param = param;
  k.name = name;
  // Already on the panel?
  for (const ShownKnob& sk : frontKnobs(d.song(), b.channel, b.track)) {
    ParamId want;
    if (!dv.island()) {
      want = dv.track ? slotParam(b.track, dv.slot, param) : channelPluginParam(b.channel, param);
      if (sk.pid == want) {
        r.why = "It is on the Front panel already.";
        return r;
      }
    }
  }
  if (!dv.island()) {  // a plain device: its own parameter
    k.dev = dv.track ? slotKey(dv.slot) : "ch";
    k.type = dv.type;
    if (dv.track) {
      Record rec = trackRecord(d.song(), b.track);
      rec.front.push_back(k);
      const std::string t = serializeRecord(rec);
      d.editMixerTrack(b.track, "Add to Front panel", [&](MixerTrack& m) { m.braid = t; });
    } else {
      Record rec = channelRecord(d.song(), b.channel);
      rec.front.push_back(k);
      const std::string t = serializeRecord(rec);
      d.editChannel(b.channel, "Add to Front panel", [&](Channel& c) { c.braid = t; });
    }
    r.ok = true;
    r.key = key;
    return r;
  }
  // A device inside a Junction: exposed as a host parameter at the knob's value.
  const ObjectId owner = dv.track ? b.track : b.channel;
  const PluginState* host = nullptr;
  if (dv.track) {
    if (const MixerTrack* mt = d.song().mixerTrack(owner)) host = &mt->slots[static_cast<size_t>(dv.slot)].plugin;
  } else if (const Channel* c = d.song().channel(owner)) {
    host = &c->plugin;
  }
  if (!host) return r;
  md::JGraph g = md::junctionOf(*host);
  const md::JNode* n = g.node(dv.node);
  if (!n) {
    r.why = "That device is gone.";
    return r;
  }
  for (const md::JLink& l : g.links)
    if (hostParam(l) && l.dst == dv.node && l.dp == param) {
      k.param = l.sp;  // exposed already (a Junction Panel knob)
    }
  PluginState ns = *host;
  if (k.param == param) {
    const float v = normalizedOf(*n, param);
    const int hp = md::jExpose(g, dv.node, param, name.empty() ? devName(*n) : name);
    if (hp < 0) {
      r.why = "This Junction has no free parameter left.";
      return r;
    }
    if (static_cast<size_t>(hp) < ns.params.size()) ns.params[static_cast<size_t>(hp)] = v;
    ns.data = md::serializeJunction(g);
    k.param = hp;
  }
  k.dev = dv.track ? slotKey(dv.slot) : "ch";
  k.type = ns.type;
  d.beginGroup("Add to Front panel");
  if (dv.track) {
    Record rec = trackRecord(d.song(), b.track);
    rec.front.push_back(k);
    const std::string t = serializeRecord(rec);
    d.editMixerTrack(b.track, "Add to Front panel", [&](MixerTrack& m) {
      m.slots[static_cast<size_t>(dv.slot)].plugin = ns;
      m.braid = t;
    });
  } else {
    Record rec = channelRecord(d.song(), b.channel);
    rec.front.push_back(k);
    const std::string t = serializeRecord(rec);
    d.editChannel(b.channel, "Add to Front panel", [&](Channel& c) {
      c.plugin = ns;
      c.braid = t;
    });
  }
  d.endGroup();
  r.ok = true;
  r.key = key;
  return r;
}

Result removeFrontKnob(Document& d, const Board& b, int index) {
  Result r;
  const std::vector<ShownKnob> v = frontKnobs(d.song(), b.channel, b.track);
  if (index < 0 || static_cast<size_t>(index) >= v.size()) {
    r.why = "No such knob.";
    return r;
  }
  const ShownKnob& k = v[static_cast<size_t>(index)];
  if (k.track) {
    Record rec = trackRecord(d.song(), b.track);
    if (static_cast<size_t>(k.index) < rec.front.size()) rec.front.erase(rec.front.begin() + k.index);
    for (Snapshot& s : rec.snaps)
      if (static_cast<size_t>(k.index) < s.values.size()) s.values.erase(s.values.begin() + k.index);
    const std::string t = serializeRecord(rec);
    d.editMixerTrack(b.track, "Remove from Front panel", [&](MixerTrack& m) { m.braid = t; });
  } else {
    Record rec = channelRecord(d.song(), b.channel);
    if (static_cast<size_t>(k.index) < rec.front.size()) rec.front.erase(rec.front.begin() + k.index);
    for (Snapshot& s : rec.snaps)
      if (static_cast<size_t>(k.index) < s.values.size()) s.values.erase(s.values.begin() + k.index);
    const std::string t = serializeRecord(rec);
    d.editChannel(b.channel, "Remove from Front panel", [&](Channel& c) { c.braid = t; });
  }
  r.ok = true;
  return r;
}

std::vector<std::string> snapshotNames(const Song& s, ObjectId channel, ObjectId track) {
  std::vector<std::string> v;
  for (const Record& r : {channelRecord(s, channel), trackRecord(s, track)})
    for (const Snapshot& sn : r.snaps)
      if (std::find(v.begin(), v.end(), sn.name) == v.end()) v.push_back(sn.name);
  return v;
}

Result storeSnapshot(Document& d, ObjectId channel, ObjectId track, const std::string& name) {
  Result r;
  const Song& s = d.song();
  d.beginGroup("Store snapshot");
  for (int z = 0; z < 2; ++z) {
    Record rec = z == 0 ? channelRecord(s, channel) : trackRecord(s, track);
    if (rec.front.empty()) continue;
    Snapshot sn;
    sn.name = name;
    for (const FrontKnob& k : rec.front) {
      ParamId pid;
      float v = 0;
      if (knobPid(s, channel, track, k, pid))
        if (auto desc = describeParam(s, pid))
          if (auto cur = getParam(s, pid)) v = static_cast<float>(desc->toNormalized(*cur));
      sn.values.push_back(v);
    }
    bool replaced = false;
    for (Snapshot& o : rec.snaps)
      if (o.name == name) o = sn, replaced = true;
    if (!replaced) rec.snaps.push_back(sn);
    const std::string t = serializeRecord(rec);
    if (z == 0)
      d.editChannel(channel, "Store snapshot", [&](Channel& c) { c.braid = t; });
    else
      d.editMixerTrack(track, "Store snapshot", [&](MixerTrack& m) { m.braid = t; });
    r.ok = true;
  }
  if (r.ok) d.endGroup();
  else {
    d.cancelGroup();
    r.why = "Add knobs to the Front panel first.";
  }
  return r;
}

Result recallSnapshot(Document& d, ObjectId channel, ObjectId track, int index) {
  Result r;
  const std::vector<std::string> names = snapshotNames(d.song(), channel, track);
  if (index < 0 || static_cast<size_t>(index) >= names.size()) {
    r.why = "No such snapshot.";
    return r;
  }
  const std::string& name = names[static_cast<size_t>(index)];
  d.beginGroup("Recall snapshot");
  for (int z = 0; z < 2; ++z) {
    const Record rec = z == 0 ? channelRecord(d.song(), channel) : trackRecord(d.song(), track);
    for (const Snapshot& sn : rec.snaps) {
      if (sn.name != name) continue;
      for (size_t k = 0; k < rec.front.size() && k < sn.values.size(); ++k) {
        ParamId pid;
        if (!knobPid(d.song(), channel, track, rec.front[k], pid)) continue;
        if (auto desc = describeParam(d.song(), pid)) d.setParam(pid, desc->fromNormalized(static_cast<double>(sn.values[k])), false);
      }
      r.ok = true;
    }
  }
  d.endGroup();
  return r;
}

// ------------------------------------------------------------------ wrap / unwrap
Result wrapSlots(Document& d, ObjectId track, int from, int to) {
  const Step step("Wrap into Junction");
  Result r;
  const MixerTrack* mt = d.song().mixerTrack(track);
  if (!mt || from < 0 || to < from || to >= static_cast<int>(mt->slots.size())) {
    r.why = "No such slots.";
    return r;
  }
  for (int k = from; k <= to; ++k)
    if (slotAutomated(d.song(), track, k)) {
      r.why = "An automated device can't go into a branch: remove its automation first.";
      return r;
    }
  Work w;
  if (!openTrack(d, track, w, r)) return r;
  // Only the range becomes one island: the parts before and after stay as they are, because the
  // partition below runs on the whole track but forces just the range together.
  std::vector<uint32_t> inRange;
  for (const auto& [id, o] : w.org)
    if (o.slot >= from && o.slot <= to) inRange.push_back(id);
  if (inRange.empty()) {
    r.why = "Nothing to wrap.";
    return r;
  }
  for (uint32_t id : inRange)
    if (w.org[id].fixed) {
      r.why = "A routed device can't go into a branch.";
      return r;
    }
  // Tie the range together with a host parameter link on its first node: the partition makes a
  // node driven by a host parameter part of an island, and the cables between keep the rest with it.
  // Cheaper and exact: mark them all as one region through a dummy feedback-free param link chain.
  // Here: a zero-range param link from the first to every other node would change the sound, so
  // instead the partition is forced on a sub-graph.
  Work sub = w;
  (void)sub;
  // Force: build parts by hand. Everything in range in signal order becomes one island.
  d.beginGroup("Wrap into Junction");
  std::vector<Part> parts;
  // Re-use partition for the whole track, then merge the parts that cover the range.
  std::vector<Part> all = partition(w, false);
  int first = -1, last = -1;
  for (int i = 0; i < static_cast<int>(all.size()); ++i)
    for (uint32_t id : all[static_cast<size_t>(i)].nodes)
      if (std::find(inRange.begin(), inRange.end(), id) != inRange.end()) {
        if (first < 0) first = i;
        last = i;
      }
  // Commit by marking: drive the range's nodes with a temporary host link so partition keeps them
  // in one island, then remove it from the island graph after building.
  const int tmpHp = freeHost(w);
  if (tmpHp < 0 || first < 0) {
    d.cancelGroup();
    r.why = "Nothing to wrap.";
    return r;
  }
  // Join the parts first..last with param links between consecutive nodes (removed after).
  std::vector<md::JLink> ties;
  for (int i = first; i < last; ++i) {
    md::JLink l;
    l.kind = md::JKind::Param;
    l.src = all[static_cast<size_t>(i)].nodes.front();
    l.sp = -77;  // never a real output: removed before the island is written
    l.dst = all[static_cast<size_t>(i + 1)].nodes.front();
    l.dp = -77;
    ties.push_back(l);
    w.g.links.push_back(l);
  }
  // A single plain part: a host link marks it as an island.
  md::JLink mark;
  mark.kind = md::JKind::Param;
  mark.src = md::kJInputs;
  mark.sp = -78;
  mark.dst = all[static_cast<size_t>(first)].nodes.front();
  mark.dp = -78;
  w.g.links.push_back(mark);
  const bool ok = commitTrack(d, w, false, r, 0);
  if (!ok) {
    d.cancelGroup();
    return r;
  }
  // Take the ties out of the island again.
  const MixerTrack* now = d.song().mixerTrack(track);
  for (int k = 0; now && k < static_cast<int>(now->slots.size()); ++k) {
    const PluginState& ps = now->slots[static_cast<size_t>(k)].plugin;
    if (ps.type != "gl.patcherfx" || !md::isJunction3(ps.data)) continue;
    md::JGraph g = md::junctionOf(ps);
    const size_t n0 = g.links.size();
    g.links.erase(std::remove_if(g.links.begin(), g.links.end(), [](const md::JLink& l) { return l.sp == -77 || l.sp == -78 || l.dp == -77 || l.dp == -78; }),
                  g.links.end());
    if (g.links.size() == n0) continue;
    PluginState ns = ps;
    ns.data = md::serializeJunction(g);
    d.editMixerTrack(track, "Wrap into Junction", [&](MixerTrack& t) { t.slots[static_cast<size_t>(k)].plugin = ns; });
    r.key = slotKey(k);
  }
  d.endGroup();
  return r;
}

Result unwrapIsland(Document& d, ObjectId track, int slot) {
  const Step step("Unwrap Junction");
  Result r;
  const MixerTrack* mt = d.song().mixerTrack(track);
  if (!mt || slot < 0 || slot >= static_cast<int>(mt->slots.size()) || mt->slots[static_cast<size_t>(slot)].plugin.type != "gl.patcherfx") {
    r.why = "Not a Junction.";
    return r;
  }
  const PluginState& ps = mt->slots[static_cast<size_t>(slot)].plugin;
  if (!straightChain(md::junctionOf(ps))) {
    r.why = "It branches: it stays one Junction.";
    return r;
  }
  if (slotAutomated(d.song(), track, slot)) {
    r.why = "This Junction's knobs are automated: it stays one device.";
    return r;
  }
  Work w;
  if (!openTrack(d, track, w, r)) return r;
  d.beginGroup("Unwrap Junction");
  if (!commitTrack(d, w, false, r, 0)) {
    d.cancelGroup();
    return r;
  }
  d.endGroup();
  return r;
}

// ------------------------------------------------------------------ presets
Preset capture(const Song& s, ObjectId channel, ObjectId track) {
  Preset p;
  if (const Channel* c = s.channel(channel)) {
    p.instrument = c->plugin;
    p.channelRecord = c->braid;
  }
  if (const MixerTrack* m = s.mixerTrack(track)) {
    p.slots = m->slots;
    p.trackRecord = m->braid;
  }
  return p;
}

std::string presetToText(const Preset& p) {
  Json j = Json::makeObject();
  j.object["format"] = str("gridline-braid");
  j.object["version"] = num(1);
  if (!p.instrument.empty()) j.object["instrument"] = pluginStateToJson(p.instrument);
  Json a = Json::makeArray();
  for (const EffectSlot& es : p.slots) {
    Json e = Json::makeObject();
    if (!es.plugin.empty()) e.object["plugin"] = pluginStateToJson(es.plugin);
    if (!es.enabled) { Json f; f.type = Json::Type::Bool; e.object["enabled"] = f; }
    if (es.mix != 1.0f) e.object["mix"] = num(static_cast<double>(es.mix));
    a.array.push_back(std::move(e));
  }
  j.object["slots"] = std::move(a);
  if (!p.channelRecord.empty()) j.object["channel"] = str(p.channelRecord);
  if (!p.trackRecord.empty()) j.object["track"] = str(p.trackRecord);
  return jsonStringify(j) + "\n";
}

bool presetFromText(const std::string& text, Preset& out) {
  out = Preset{};
  Json j;
  if (!jsonParse(text, j) || !j.is(Json::Type::Object) || j.text("format") != "gridline-braid") return false;
  if (const Json* i = j.find("instrument")) out.instrument = pluginStateFromJson(*i);
  if (const Json* a = j.find("slots"); a && a->is(Json::Type::Array))
    for (const Json& e : a->array) {
      EffectSlot es;
      if (const Json* p = e.find("plugin")) es.plugin = pluginStateFromJson(*p);
      if (const Json* en = e.find("enabled"); en && en->is(Json::Type::Bool)) es.enabled = en->boolean;
      es.mix = static_cast<float>(std::clamp(e.num("mix", 1.0), 0.0, 1.0));
      if (static_cast<int>(out.slots.size()) < kMaxEffectSlots) out.slots.push_back(es);
    }
  out.slots.resize(std::max(out.slots.size(), static_cast<size_t>(kDefaultEffectSlots)));
  out.channelRecord = j.text("channel");
  out.trackRecord = j.text("track");
  return true;
}

Result applyPreset(Document& d, ObjectId channel, ObjectId track, const Preset& p) {
  const Step step("Load Braid preset");
  Result r;
  const Channel* c = d.song().channel(channel);
  const MixerTrack* m = d.song().mixerTrack(track);
  if (!m) {
    r.why = "No mixer track.";
    return r;
  }
  d.beginGroup("Load Braid preset");
  if (c && !p.instrument.empty())
    d.editChannel(channel, "Load Braid preset", [&](Channel& ch) {
      ch.plugin = p.instrument;
      normalizePluginState(ch.plugin);
      ch.braid = p.channelRecord;
    });
  d.editMixerTrack(track, "Load Braid preset", [&](MixerTrack& t) {
    for (size_t k = 0; k < t.slots.size(); ++k) {
      EffectSlot es = k < p.slots.size() ? p.slots[k] : EffectSlot{};
      if (!es.plugin.empty()) normalizePluginState(es.plugin);
      es.uid = 0;
      t.slots[k] = es;
    }
    t.braid = p.trackRecord;
  });
  d.endGroup();
  r.ok = true;
  return r;
}

ObjectId ownTrack(Document& d, ObjectId channel) {
  const Channel* c = d.song().channel(channel);
  if (!c) return kNoId;
  const ObjectId shared = c->mixerTrack != kNoId && d.song().mixerTrack(c->mixerTrack) ? c->mixerTrack : d.song().masterId();
  const MixerTrack* sm = d.song().mixerTrack(shared);
  if (!sm) return kNoId;
  const MixerTrack copy = *sm;
  d.beginGroup("Give the channel its own track");
  const ObjectId nt = d.addMixerTrack();
  if (nt == kNoId) {
    d.cancelGroup();
    return kNoId;
  }
  const std::string name = c->name;
  const bool master = shared == d.song().masterId();
  d.editMixerTrack(nt, "Give the channel its own track", [&](MixerTrack& t) {
    t.name = name;
    if (!master) {  // a copy of what it heard (its effects and routing)
      t.slots = copy.slots;
      for (EffectSlot& es : t.slots) es.uid = 0;
      t.sends = copy.sends;
      t.braid = copy.braid;
    }
  });
  d.routeChannel(channel, nt);
  d.endGroup();
  return nt;
}

}  // namespace gl::braid
