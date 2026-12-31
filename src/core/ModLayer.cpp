// Gridline - K-476 M1: the modulation layer (see ModLayer.h).
#include "ModLayer.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <unordered_map>
#include <vector>
#include "Document.h"
#include "GsfPath.h"
#include "Lfo.h"
#include "Macros.h"
#include "PluginInfo.h"

namespace gl::mod {

namespace {

constexpr int kLocalMax = 64;  // links a provider reports per plugin (more are ignored)

std::map<std::string, LocalProvider*>& providers() {
  static std::map<std::string, LocalProvider*> m;
  return m;
}

bool isBoard(ModKind k) { return k == ModKind::Lfo || k == ModKind::Chaos || k == ModKind::Random || k == ModKind::Envelope; }

uint64_t fnv(uint64_t h, uint64_t v) {
  for (int k = 0; k < 8; ++k) {
    h ^= (v >> (8 * k)) & 0xFF;
    h *= 1099511628211ull;
  }
  return h;
}
uint64_t fnvF(uint64_t h, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  return fnv(h, u);
}
uint64_t fnvS(uint64_t h, const std::string& s) {
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return fnv(h, s.size());
}

// The plugin state a (owner, slot) names: a channel's instrument (slot -1) or a mixer slot's effect.
const PluginState* stateAt(const Song& s, ObjectId owner, int slot) {
  if (slot < 0) {
    const Channel* c = s.channel(owner);
    return c ? &c->plugin : nullptr;
  }
  const MixerTrack* t = s.mixerTrack(owner);
  return t && static_cast<size_t>(slot) < t->slots.size() ? &t->slots[static_cast<size_t>(slot)].plugin : nullptr;
}
// A plugin parameter's (owner, slot, index); false for every other parameter.
bool pluginParamOf(const Song& s, ParamId pid, ObjectId& owner, int& slot, int& k) {
  if (s.channel(pid.owner)) {
    if (pid.index >= kChannelPluginBase && pid.index < kNoteFxBase) {
      owner = pid.owner, slot = -1, k = static_cast<int>(pid.index - kChannelPluginBase);
      return true;
    }
    return false;
  }
  if (s.mixerTrack(pid.owner) && pid.index >= kSlotBase) {
    const uint32_t rel = pid.index - kSlotBase, kk = rel % kSlotStride;
    if (kk >= kSlotEnable) return false;
    owner = pid.owner, slot = static_cast<int>(rel / kSlotStride), k = static_cast<int>(kk);
    return true;
  }
  return false;
}
ParamId pluginParam(ObjectId owner, int slot, int k) { return slot < 0 ? channelPluginParam(owner, k) : slotParam(owner, slot, k); }

double baseNorm(const Song& s, ParamId pid) {
  const auto d = describeParam(s, pid);
  const auto v = getParam(s, pid);
  if (!d || !v) return 0.5;
  return std::clamp(d->toNormalized(*v), 0.0, 1.0);
}

void swingRange(LinkView& v, double base) {
  if (!v.around) {
    v.lo = std::clamp(std::min(v.lo, v.hi), 0.0f, 1.0f), v.hi = std::clamp(std::max(v.lo, v.hi), 0.0f, 1.0f);
    return;
  }
  const double a = std::fabs(static_cast<double>(v.depth));
  double lo = base - a, hi = base + a;
  // One-way links (up / down only): the sign of the amount picks the side.
  const bool up = (v.direction == kModUpOnly) == (v.depth >= 0);
  if (v.direction != kModBothWays) (up ? lo : hi) = base;
  v.lo = static_cast<float>(std::clamp(lo, 0.0, 1.0)), v.hi = static_cast<float>(std::clamp(hi, 0.0, 1.0));
}

// --- the index -------------------------------------------------------------------------------------------
struct Index {
  std::vector<LinkView> views;  // grouped by target in first-seen order; inside a group, the layer's order
  std::unordered_map<uint64_t, std::pair<int, int>> byTarget;  // packed pid -> (first, count)
  std::unordered_map<LinkId, int> byId;
  std::vector<std::pair<uint64_t, ParamId>> bySource;  // (source hash, target), sorted by source hash
};
uint64_t sourceHash(const ModSourceRef& r) {
  uint64_t h = 1469598103934665603ull;
  h = fnv(h, static_cast<uint64_t>(isBoard(r.kind) ? ModKind::Lfo : r.kind));
  h = fnv(h, r.owner);
  h = fnv(h, static_cast<uint64_t>(static_cast<int64_t>(r.slot)));
  return fnv(h, static_cast<uint64_t>(static_cast<int64_t>(r.output)));
}

void addView(std::vector<LinkView>& all, const Song& s, const ModSourceRef& src, ParamId target, float depth, float lo, float hi,
             bool around, uint8_t direction, bool enabled, bool invert) {
  LinkView v;
  v.src = src, v.target = target, v.depth = depth, v.lo = lo, v.hi = hi, v.around = around, v.direction = direction;
  v.enabled = enabled, v.invert = invert;
  v.id = linkId(src, target);
  v.colour = colourOf(s, src);
  all.push_back(v);
}

void build(const Song& s, Index& ix) {
  ix = Index{};
  std::vector<LinkView> all;
  // Board links, then each target's other song link, then MIDI, then local (grouped per target below).
  for (int pass = 0; pass < 2; ++pass)
    for (const ModLink& l : s.modLinks) {
      if (l.isLfo() != (pass == 0)) continue;
      const bool around = l.isLfo() && l.mode == kModAround;
      addView(all, s, sourceOf(s, l), {l.owner, l.index}, around ? l.amount : l.max - l.min, l.min, l.max, around, l.direction, l.enabled, l.invert);
    }
  for (size_t i = 0; i < s.links.size(); ++i) {
    const ControllerLink& m = s.links[i];
    if (m.action != RemoteAction::None) continue;
    addView(all, s, ModSourceRef{ModKind::Midi, static_cast<ObjectId>(i), -1, 0}, {m.owner, m.index}, m.max - m.min, m.min, m.max, false,
            kModBothWays, true, m.invert);
  }
  if (!providers().empty()) {
    LocalLinkInfo buf[kLocalMax];
    auto local = [&](const PluginState& st, ObjectId owner, int slot) {
      LocalProvider* p = localProvider(st.type);
      if (!p) return;
      const int n = std::min(p->links(st, buf, kLocalMax), kLocalMax);
      for (int k = 0; k < n; ++k)
        addView(all, s, localSource(owner, slot, buf[k].source), pluginParam(owner, slot, buf[k].param), buf[k].depth, 0, 0, true, kModBothWays,
                buf[k].enabled, buf[k].invert);
    };
    for (const Channel& c : s.channels) local(c.plugin, c.id, -1);
    for (const MixerTrack& t : s.mixer)
      for (size_t k = 0; k < t.slots.size(); ++k)
        if (!t.slots[k].plugin.empty()) local(t.slots[k].plugin, t.id, static_cast<int>(k));
  }
  // Group by target, keeping the order inside each group.
  std::vector<uint64_t> order;
  std::unordered_map<uint64_t, std::vector<int>> groups;
  for (size_t i = 0; i < all.size(); ++i) {
    const uint64_t key = all[i].target.packed();
    auto& g = groups[key];
    if (g.empty()) order.push_back(key);
    g.push_back(static_cast<int>(i));
  }
  ix.views.reserve(all.size());
  for (uint64_t key : order) {
    const auto& g = groups[key];
    ix.byTarget[key] = {static_cast<int>(ix.views.size()), static_cast<int>(g.size())};
    for (int i : g) ix.views.push_back(all[static_cast<size_t>(i)]);
  }
  for (size_t i = 0; i < ix.views.size(); ++i) {
    ix.byId[ix.views[i].id] = static_cast<int>(i);
    ix.bySource.push_back({sourceHash(ix.views[i].src), ix.views[i].target});
  }
  std::stable_sort(ix.bySource.begin(), ix.bySource.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
}

void refreshBases(const Song& s, Index& ix) {
  for (auto& [key, range] : ix.byTarget) {
    const double base = baseNorm(s, ParamId::unpack(key));
    for (int i = range.first; i < range.first + range.second; ++i) swingRange(ix.views[static_cast<size_t>(i)], base);
  }
}

// Everything the index reads, hashed (no allocation).
uint64_t fingerprint(const Song& s) {
  uint64_t h = 1469598103934665603ull;
  for (const ModLink& l : s.modLinks) {
    h = fnv(h, l.sourceOwner), h = fnv(h, static_cast<uint64_t>(static_cast<int64_t>(l.sourceSlot))), h = fnv(h, static_cast<uint64_t>(l.sourceOutput));
    h = fnv(h, l.owner), h = fnv(h, l.index), h = fnvF(h, l.min), h = fnvF(h, l.max), h = fnvF(h, l.amount);
    h = fnv(h, (static_cast<uint64_t>(l.mode) << 16) | (static_cast<uint64_t>(l.direction) << 8) | (l.invert ? 2u : 0u) | (l.enabled ? 1u : 0u));
  }
  h = fnv(h, s.modLinks.size());
  for (const SongLfo& l : s.lfos) h = fnv(fnv(fnv(h, l.id), static_cast<uint64_t>(l.kind)), static_cast<uint64_t>(l.colour));
  h = fnv(h, s.lfos.size());
  for (const ControllerLink& m : s.links) {
    h = fnv(h, m.owner), h = fnv(h, m.index), h = fnvF(h, m.min), h = fnvF(h, m.max);
    h = fnv(h, static_cast<uint64_t>(m.action) | (m.invert ? 256u : 0u));
  }
  h = fnv(h, s.links.size());
  if (!providers().empty()) {
    auto local = [&](const PluginState& st) {
      if (localProvider(st.type)) h = fnvS(fnvS(h, st.type), st.data), h = fnvS(h, st.model);
    };
    for (const Channel& c : s.channels) local(c.plugin);
    for (const MixerTrack& t : s.mixer)
      for (const EffectSlot& e : t.slots) local(e.plugin);
  }
  return h;
}

struct Cache {
  uint64_t docRev = ~0ull, fp = 0, counter = 1;
  // The song's link storage when last checked: a new Document at a recycled address (same revision
  // number, other links) is caught without hashing on every call.
  const void* storage[3] = {nullptr, nullptr, nullptr};
  size_t sizes[3] = {0, 0, 0};
  Index ix;
};
std::unordered_map<const Document*, Cache>& caches() {
  static std::unordered_map<const Document*, Cache> m;
  return m;
}
Cache& cacheFor(const Document& d) {
  Cache& c = caches()[&d];
  const uint64_t rev = d.revision();
  const Song& s = d.song();
  const void* storage[3] = {s.modLinks.data(), s.links.data(), s.lfos.data()};
  const size_t sizes[3] = {s.modLinks.size(), s.links.size(), s.lfos.size()};
  bool moved = false;
  for (int k = 0; k < 3; ++k) moved = moved || storage[k] != c.storage[k] || sizes[k] != c.sizes[k];
  if (moved) {
    for (int k = 0; k < 3; ++k) c.storage[k] = storage[k], c.sizes[k] = sizes[k];
    if (c.docRev == rev) c.docRev = ~0ull - 1;  // checked below (not "first": the counter moves on a change)
  }
  if (rev != c.docRev) {
    const bool first = c.docRev == ~0ull && c.fp == 0;
    c.docRev = rev;
    const uint64_t fp = fingerprint(d.song());
    if (first || fp != c.fp) {
      c.fp = fp;
      if (!first) ++c.counter;
      build(d.song(), c.ix);
    }
    refreshBases(d.song(), c.ix);
  }
  return c;
}

int copyOut(const Index& ix, ParamId target, LinkView* out, int max) {
  const auto it = ix.byTarget.find(target.packed());
  if (it == ix.byTarget.end()) return 0;
  const int n = it->second.second;
  for (int k = 0; k < n && k < max; ++k) out[k] = ix.views[static_cast<size_t>(it->second.first + k)];
  return n;
}
int sourcesOut(const Index& ix, const ModSourceRef& src, ParamId* out, int max) {
  const uint64_t h = sourceHash(src);
  auto it = std::lower_bound(ix.bySource.begin(), ix.bySource.end(), h, [](const auto& e, uint64_t v) { return e.first < v; });
  int n = 0;
  for (; it != ix.bySource.end() && it->first == h; ++it, ++n)
    if (n < max) out[n] = it->second;
  return n;
}

// Key parsing: "#obj:12/param:1100" -> {obj:12, param:1100}.
bool keyField(const std::string& key, const char* name, long long& v) {
  const std::string want = std::string(name) + ":";
  size_t at = 0;
  while (at < key.size()) {
    if (key[at] == '#' || key[at] == '/') ++at;
    if (key.compare(at, want.size(), want) == 0) {
      v = std::atoll(key.c_str() + at + want.size());
      return true;
    }
    const size_t next = key.find('/', at);
    if (next == std::string::npos) break;
    at = next;
  }
  return false;
}

std::string ownerName(const Song& s, ObjectId owner) {
  if (owner == kSongId) return "Performance";
  if (const Channel* c = s.channel(owner)) return c->name;
  if (const MixerTrack* t = s.mixerTrack(owner)) return t->name.empty() ? "Mixer " + std::to_string(s.mixerIndex(owner)) : t->name;
  return "?";
}

// Edits the song link a view stands for (board: that LFO's link; other: the target's one other link).
bool editSongLink(Document& d, const LinkView& v, const std::string& label, const std::function<void(ModLink&)>& fn, uint64_t mergeKey) {
  if (isBoard(v.src.kind)) return d.editLfoLink(v.src.owner, v.target, label, fn, mergeKey);
  if (v.src.kind == ModKind::Macro || v.src.kind == ModKind::Controller) return d.editModLink(v.target, label, fn, mergeKey);
  return false;
}
// Edits a local link through its provider, in one step of the plugin's channel or mixer track.
bool editLocal(Document& d, const LinkView& v, const std::string& label, const std::function<bool(LocalProvider&, PluginState&)>& fn,
               uint64_t mergeKey) {
  const PluginState* st = stateAt(d.song(), v.src.owner, v.src.slot);
  LocalProvider* p = st ? localProvider(st->type) : nullptr;
  if (!p) return false;
  bool ok = false;
  if (v.src.slot < 0)
    d.editChannel(v.src.owner, label, [&](Channel& c) { ok = fn(*p, c.plugin); }, mergeKey);
  else
    d.editMixerTrack(v.src.owner, label, [&](MixerTrack& t) {
      if (static_cast<size_t>(v.src.slot) < t.slots.size()) ok = fn(*p, t.slots[static_cast<size_t>(v.src.slot)].plugin);
    }, mergeKey);
  return ok;
}
LocalLinkInfo localInfo(const LinkView& v) {
  LocalLinkInfo l;
  l.source = v.src.output, l.depth = v.depth, l.enabled = v.enabled, l.invert = v.invert;
  return l;
}

}  // namespace

// --- sources -------------------------------------------------------------------------------------------

const char* kindName(ModKind k) {
  switch (k) {
    case ModKind::Lfo: return "LFO";
    case ModKind::Chaos: return "Chaos";
    case ModKind::Random: return "Random";
    case ModKind::Envelope: return "Envelope";
    case ModKind::Macro: return "Macro";
    case ModKind::Controller: return "Controller";
    case ModKind::Midi: return "MIDI";
    case ModKind::Local: return "Local";
    default: return "";
  }
}

ModSourceRef sourceOf(const Song& s, const ModLink& l) {
  if (l.isLfo()) return boardSource(s, l.sourceOwner);
  if (l.sourceSlot == kLayerMacroSlot) return macroSource(l.sourceOwner, l.sourceOutput);
  return controllerSource(l.sourceOwner, l.sourceSlot, l.sourceOutput);
}

ModSourceRef boardSource(const Song& s, ObjectId lfo) {
  const SongLfo* l = s.lfo(lfo);
  ModKind k = ModKind::Lfo;
  if (l && l->kind == LfoKind::Chaos) k = ModKind::Chaos;
  if (l && l->kind == LfoKind::Random) k = ModKind::Random;
  if (l && l->kind == LfoKind::Envelope) k = ModKind::Envelope;  // K-476 M2
  return {k, lfo, kSongLfoSlot, 0};
}
ModSourceRef macroSource(ObjectId owner, int k) { return {ModKind::Macro, owner, kLayerMacroSlot, k}; }
ModSourceRef controllerSource(ObjectId owner, int slot, int output) { return {ModKind::Controller, owner, slot, output}; }
ModSourceRef localSource(ObjectId owner, int slot, int output) { return {ModKind::Local, owner, slot, output}; }

bool exists(const Song& s, const ModSourceRef& r) {
  switch (r.kind) {
    case ModKind::Lfo:
    case ModKind::Chaos:
    case ModKind::Random:
    case ModKind::Envelope: return s.lfo(r.owner) != nullptr;
    case ModKind::Macro: return r.output >= 0 && r.output < kLayerMacros && isControllerSource(s, r.owner, kLayerMacroSlot);
    case ModKind::Controller: {
      const PluginState* st = stateAt(s, r.owner, r.slot);
      const PluginInfo* info = st && !st->empty() ? findPlugin(st->type) : nullptr;
      return info && r.output >= 0 && static_cast<size_t>(r.output) < info->outputs.size();
    }
    case ModKind::Midi: return r.owner < s.links.size();
    case ModKind::Local: {
      const PluginState* st = stateAt(s, r.owner, r.slot);
      LocalProvider* p = st ? localProvider(st->type) : nullptr;
      if (!p) return false;
      LocalSourceInfo buf[32];
      const int n = std::min(p->sources(*st, buf, 32), 32);
      for (int k = 0; k < n; ++k)
        if (buf[k].id == r.output) return true;
      return false;
    }
    default: return false;
  }
}

std::string sourceName(const Song& s, const ModSourceRef& r) {
  if (!exists(s, r)) return "";
  switch (r.kind) {
    case ModKind::Lfo:
    case ModKind::Chaos:
    case ModKind::Random:
    case ModKind::Envelope: return lfo::label(s, r.owner);
    case ModKind::Macro: return ownerName(s, r.owner) + " \xC2\xB7 " + macro::name(s, r.owner, r.output);
    case ModKind::Controller: {
      const PluginState* st = stateAt(s, r.owner, r.slot);
      const PluginInfo* info = findPlugin(st->type);
      return ownerName(s, r.owner) + " \xC2\xB7 " + info->name + " \xC2\xB7 " + info->outputs[static_cast<size_t>(r.output)];
    }
    case ModKind::Midi: {
      const ControllerLink& m = s.links[r.owner];
      return (m.source == RemoteSource::CC ? "CC " : "MIDI ") + std::to_string(m.cc);
    }
    case ModKind::Local: {
      const PluginState* st = stateAt(s, r.owner, r.slot);
      const PluginInfo* info = findPlugin(st->type);
      LocalSourceInfo buf[32];
      const int n = std::min(localProvider(st->type)->sources(*st, buf, 32), 32);
      for (int k = 0; k < n; ++k)
        if (buf[k].id == r.output) return (info ? info->name : st->type) + " \xC2\xB7 " + buf[k].name;
      return "";
    }
    default: return "";
  }
}

ColourRole colourOf(const Song& s, const ModSourceRef& r) {
  ColourRole c;
  switch (r.kind) {
    case ModKind::Lfo:
    case ModKind::Chaos:
    case ModKind::Random:
      c.family = ColourFamily::Lfo;
      if (const SongLfo* l = s.lfo(r.owner)) c.index = static_cast<uint8_t>(std::clamp(l->colour, 0, kLfoColours - 1));
      break;
    case ModKind::Envelope:  // K-476 M2: its board colour, in the envelope family
      c.family = ColourFamily::Envelope;
      if (const SongLfo* l = s.lfo(r.owner)) c.index = static_cast<uint8_t>(std::clamp(l->colour, 0, kLfoColours - 1));
      break;
    case ModKind::Macro: c.family = ColourFamily::Macro, c.index = static_cast<uint8_t>(std::clamp(r.output, 0, 7)); break;
    case ModKind::Controller: c.family = ColourFamily::Controller, c.index = static_cast<uint8_t>(std::clamp(r.output, 0, 3)); break;
    case ModKind::Midi: c.family = ColourFamily::Midi; break;
    case ModKind::Local: {
      c.family = ColourFamily::Local;
      const PluginState* st = stateAt(s, r.owner, r.slot);
      if (LocalProvider* p = st ? localProvider(st->type) : nullptr) {
        LocalSourceInfo buf[32];
        const int n = std::min(p->sources(*st, buf, 32), 32);
        for (int k = 0; k < n; ++k)
          if (buf[k].id == r.output) c.index = static_cast<uint8_t>(std::clamp(buf[k].colour, 0, 7));
      }
      break;
    }
    default: break;
  }
  return c;
}

// --- links ---------------------------------------------------------------------------------------------

LinkId linkId(const ModSourceRef& src, ParamId target) {
  if (!src.valid()) return 0;
  const uint64_t h = fnv(sourceHash(src), target.packed());
  return h ? h : 1;
}

uint64_t revision(const Document& d) { return cacheFor(d).counter; }

int linksOn(const Document& d, ParamId target, LinkView* out, int max) { return copyOut(cacheFor(d).ix, target, out, max); }
int targetsOf(const Document& d, const ModSourceRef& src, ParamId* out, int max) { return sourcesOut(cacheFor(d).ix, src, out, max); }

std::vector<ParamId> allTargets(const Document& d) {
  const Index& ix = cacheFor(d).ix;
  std::vector<ParamId> out;
  for (const LinkView& v : ix.views)  // (grouped by target in the song's order)
    if (out.empty() || !(out.back() == v.target)) out.push_back(v.target);
  return out;
}

bool find(const Document& d, LinkId id, LinkView& out) {
  const Cache& c = cacheFor(d);
  const auto it = c.ix.byId.find(id);
  if (it == c.ix.byId.end()) return false;
  out = c.ix.views[static_cast<size_t>(it->second)];
  return true;
}

int linksOn(const Song& s, ParamId target, LinkView* out, int max) {
  Index ix;
  build(s, ix);
  refreshBases(s, ix);
  return copyOut(ix, target, out, max);
}
int targetsOf(const Song& s, const ModSourceRef& src, ParamId* out, int max) {
  Index ix;
  build(s, ix);
  return sourcesOut(ix, src, out, max);
}

bool canLink(const Song& s, const ModSourceRef& src, ParamId target, std::string* why, std::string* warn) {
  auto no = [&](const char* text) {
    if (why) *why = text;
    return false;
  };
  if (!exists(s, src)) return no("That source is not in the project.");
  if (src.kind == ModKind::Midi) return no("MIDI links are made with Link to controller.");
  const auto d = describeParam(s, target);
  if (!d) return no("That is not a parameter.");
  if (target.owner == kSongId || target.owner == kNoId) return no("Song-wide settings are not modulated.");
  if (isBoard(src.kind)) {
    if (target.owner == src.owner) return no("A source cannot move its own settings.");
    if (!lfo::canTarget(s, target)) return no("This parameter cannot be moved by a source.");
    std::string loop;
    if (lfo::wouldLoop(s, lfo::makeLink(src.owner, target), &loop)) return no(loop.empty() ? "That would make a loop." : loop.c_str());
  } else if (src.kind == ModKind::Macro) {
    if (macro::wouldLoop(s, src.owner, src.output, target)) return no("That would make a loop through the macros.");
    ModLink l;
    l.sourceOwner = src.owner, l.sourceSlot = kLayerMacroSlot, l.sourceOutput = src.output, l.owner = target.owner, l.index = target.index;
    std::string loop;
    if (lfo::wouldLoop(s, l, &loop)) return no(loop.empty() ? "That would make a loop." : loop.c_str());
  } else if (src.kind == ModKind::Controller) {
    ModLink l;
    l.sourceOwner = src.owner, l.sourceSlot = src.slot, l.sourceOutput = src.output, l.owner = target.owner, l.index = target.index;
    std::string loop;
    if (lfo::wouldLoop(s, l, &loop)) return no(loop.empty() ? "That would make a loop." : loop.c_str());
  } else if (src.kind == ModKind::Local) {
    ObjectId o = kNoId;
    int slot = 0, k = 0;
    if (!pluginParamOf(s, target, o, slot, k) || o != src.owner || slot != src.slot) return no("A plugin's own source moves only that plugin's controls.");
  }
  if (warn) {
    warn->clear();
    if (d->kind == ParamKind::Toggle) *warn = d->name + " is a switch: it flips between off and on.";
    else if (d->kind == ParamKind::Choice) *warn = d->name + " has " + std::to_string(d->choices.size()) + " steps: it jumps between them.";
    else if (d->steps > 0) *warn = d->name + " has " + std::to_string(d->steps + 1) + " steps: it jumps between them.";  // K-476 M3
  }
  return true;
}

std::string depthText(const Song& s, ParamId target, float depth) {
  const auto d = describeParam(s, target);
  const char* sign = depth < 0 ? "-" : "+";
  const double a = std::fabs(static_cast<double>(depth));
  char buf[64];
  const bool linear = d && d->kind == ParamKind::Continuous && d->scale == ParamScale::Linear;
  // Units a change reads well in ("+3 st", "-6.0 dB"); others ("pan", "x", none) read in percent of the range.
  static const char* const kDeltaUnits[] = {"ct", "st", "dB", "ms", "s", "Hz", "kHz", "BPM", "bpm", "deg", "\xC2\xB0", "semitones", "cents"};
  bool measure = false;
  if (d)
    for (const char* u : kDeltaUnits) measure = measure || d->unit == u;
  if (linear && measure) {
    const double delta = a * (d->max - d->min) * (d->dispScale != 0.0 ? std::fabs(d->dispScale) : 1.0);
    const int dec = delta >= 100 ? 0 : delta >= 10 ? 1 : 2;
    std::snprintf(buf, sizeof buf, "%s%.*f %s", sign, dec, delta, d->unit.c_str());
  } else {
    std::snprintf(buf, sizeof buf, "%s%.0f %%", sign, a * 100.0);
  }
  return buf;
}

// --- edits ---------------------------------------------------------------------------------------------

LinkId add(Document& d, const ModSourceRef& src, ParamId target, float depth) {
  if (!canLink(d.song(), src, target)) return 0;
  depth = std::clamp(depth, -1.0f, 1.0f);
  const LinkId id = linkId(src, target);
  const float n0 = static_cast<float>(baseNorm(d.song(), target));
  const float n1 = std::clamp(n0 + depth, 0.0f, 1.0f);
  bool ok = false;
  if (isBoard(src.kind)) {
    d.beginGroup("modulate");
    ok = lfo::link(d, src.owner, target, depth);
    if (ok) d.editLfoLink(src.owner, target, "modulate", [&](ModLink& l) { l.amount = depth; });
    d.endGroup();
  } else if (src.kind == ModKind::Macro) {
    d.beginGroup("link to macro");
    const bool hosted = lfo::hostedParam(d.song(), target);
    ok = macro::link(d, target, src.owner, src.output);
    if (ok)
      d.editModLink(target, "link to macro", [&](ModLink& l) {
        l.min = n0, l.max = n1;
        if (hosted) l.smoothMs = lfo::kHostedLinkSmoothMs;  // K-476 M3
      });
    d.endGroup();
  } else if (src.kind == ModKind::Controller) {
    ModLink l;
    l.sourceOwner = src.owner, l.sourceSlot = src.slot, l.sourceOutput = src.output;
    l.owner = target.owner, l.index = target.index, l.min = n0, l.max = n1;
    if (lfo::hostedParam(d.song(), target)) l.smoothMs = lfo::kHostedLinkSmoothMs;  // K-476 M3
    ok = d.setModLink(l);
  } else if (src.kind == ModKind::Local) {
    ObjectId o = kNoId;
    int slot = 0, k = 0;
    pluginParamOf(d.song(), target, o, slot, k);
    LinkView v;
    v.src = src, v.target = target;
    LocalLinkInfo info;
    info.source = src.output, info.param = k, info.depth = depth;
    ok = editLocal(d, v, "modulate", [&](LocalProvider& p, PluginState& st) { return p.setLink(st, info); }, 0);
  }
  return ok ? id : 0;
}

bool setDepth(Document& d, LinkId id, float depth, uint64_t mergeKey) {
  LinkView v;
  if (!find(d, id, v)) return false;
  depth = std::clamp(depth, -1.0f, 1.0f);
  if (v.src.kind == ModKind::Local) {
    ObjectId o = kNoId;
    int slot = 0, k = 0;
    pluginParamOf(d.song(), v.target, o, slot, k);
    LocalLinkInfo info;
    info.source = v.src.output, info.param = k, info.depth = depth, info.enabled = v.enabled, info.invert = v.invert;
    return editLocal(d, v, "modulation depth", [&](LocalProvider& p, PluginState& st) { return p.setLink(st, info); }, mergeKey);
  }
  return editSongLink(d, v, "modulation depth", [&](ModLink& l) {
    if (l.isLfo() && l.mode == kModAround) l.amount = depth;
    else l.max = std::clamp(l.min + depth, 0.0f, 1.0f);
  }, mergeKey);
}

bool remove(Document& d, LinkId id) {
  LinkView v;
  if (!find(d, id, v)) return false;
  if (isBoard(v.src.kind)) return d.removeLfoLink(v.src.owner, v.target);
  if (v.src.kind == ModKind::Macro || v.src.kind == ModKind::Controller) return d.removeModLink(v.target);
  if (v.src.kind == ModKind::Local) {
    ObjectId o = kNoId;
    int slot = 0, k = 0;
    pluginParamOf(d.song(), v.target, o, slot, k);
    return editLocal(d, v, "remove modulation", [&](LocalProvider& p, PluginState& st) { return p.removeLink(st, v.src.output, k); }, 0);
  }
  return false;
}

namespace {
bool setFlag(Document& d, LinkId id, bool on, bool invertFlag) {
  LinkView v;
  if (!find(d, id, v)) return false;
  const char* label = invertFlag ? "invert modulation" : on ? "switch modulation on" : "switch modulation off";
  if (v.src.kind == ModKind::Local) {
    ObjectId o = kNoId;
    int slot = 0, k = 0;
    pluginParamOf(d.song(), v.target, o, slot, k);
    LocalLinkInfo info = localInfo(v);
    info.param = k;
    (invertFlag ? info.invert : info.enabled) = on;
    return editLocal(d, v, label, [&](LocalProvider& p, PluginState& st) { return p.setLink(st, info); }, 0);
  }
  return editSongLink(d, v, label, [&](ModLink& l) { (invertFlag ? l.invert : l.enabled) = on; }, 0);
}
}  // namespace

bool setEnabled(Document& d, LinkId id, bool on) { return setFlag(d, id, on, false); }
bool setInvert(Document& d, LinkId id, bool on) { return setFlag(d, id, on, true); }

// --- paths ---------------------------------------------------------------------------------------------

std::string paramPath(ParamId target) {
  return "param[#obj:" + std::to_string(target.owner) + "/param:" + std::to_string(target.index) + "]";
}

std::string sourceKey(const ModSourceRef& r) {
  const std::string o = std::to_string(r.owner);
  switch (r.kind) {
    case ModKind::Lfo:
    case ModKind::Chaos:
    case ModKind::Random: return "lfo[#lfo:" + o + "]";
    case ModKind::Envelope: return "env[#env:" + o + "]";
    case ModKind::Macro: return "macro[#obj:" + o + "/macro:" + std::to_string(r.output) + "]";
    case ModKind::Controller:
      return r.slot < 0 ? "ctl[#obj:" + o + "/out:" + std::to_string(r.output) + "]"
                        : "ctl[#obj:" + o + "/slot:" + std::to_string(r.slot) + "/out:" + std::to_string(r.output) + "]";
    case ModKind::Midi: return "midi[#link:" + o + "]";
    case ModKind::Local:
      return r.slot < 0 ? "local[#obj:" + o + "/src:" + std::to_string(r.output) + "]"
                        : "local[#obj:" + o + "/slot:" + std::to_string(r.slot) + "/src:" + std::to_string(r.output) + "]";
    default: return "";
  }
}

std::string linkPath(const Song& s, LinkId id) {
  Index ix;
  build(s, ix);
  const auto it = ix.byId.find(id);
  if (it == ix.byId.end()) return "";
  const LinkView& v = ix.views[static_cast<size_t>(it->second)];
  return paramPath(v.target) + "/mods/" + sourceKey(v.src);
}

namespace {
// The link a parsed path names (first three segments), 0 when none.
LinkId fromSegments(const Document& d, const gsf::Path& p) {
  if (!p.prefix.empty() || p.segs.size() < 3 || p.segs[0].name != "param" || p.segs[1].name != "mods") return 0;
  long long obj = 0, param = 0;
  if (!keyField(p.segs[0].key, "obj", obj) || !keyField(p.segs[0].key, "param", param)) return 0;
  const ParamId target{static_cast<ObjectId>(obj), static_cast<uint32_t>(param)};
  const gsf::Segment& sg = p.segs[2];
  long long a = 0, b = 0, slot = -1;
  ModSourceRef src;
  if (sg.name == "lfo" && keyField(sg.key, "lfo", a)) src = boardSource(d.song(), static_cast<ObjectId>(a));
  else if (sg.name == "env" && keyField(sg.key, "env", a)) src = {ModKind::Envelope, static_cast<ObjectId>(a), kSongLfoSlot, 0};
  else if (sg.name == "macro" && keyField(sg.key, "obj", a) && keyField(sg.key, "macro", b)) src = macroSource(static_cast<ObjectId>(a), static_cast<int>(b));
  else if (sg.name == "ctl" && keyField(sg.key, "obj", a) && keyField(sg.key, "out", b)) {
    keyField(sg.key, "slot", slot);
    src = controllerSource(static_cast<ObjectId>(a), static_cast<int>(slot), static_cast<int>(b));
  } else if (sg.name == "midi" && keyField(sg.key, "link", a)) src = {ModKind::Midi, static_cast<ObjectId>(a), -1, 0};
  else if (sg.name == "local" && keyField(sg.key, "obj", a) && keyField(sg.key, "src", b)) {
    keyField(sg.key, "slot", slot);
    src = localSource(static_cast<ObjectId>(a), static_cast<int>(slot), static_cast<int>(b));
  }
  const LinkId id = linkId(src, target);
  LinkView v;
  return id && find(d, id, v) ? id : 0;
}
}  // namespace

LinkId linkFromPath(const Document& d, const std::string& path) {
  gsf::Path p;
  if (!gsf::parse(path, p) || p.segs.size() != 3) return 0;
  return fromSegments(d, p);
}

bool runCommand(Document& d, const std::string& path, double arg, std::string* err) {
  auto fail = [&](const std::string& text) {
    if (err) *err = text;
    return false;
  };
  gsf::Path p;
  std::string perr;
  if (!gsf::parse(path, p, &perr)) return fail("Not a path: " + perr);
  if (p.segs.size() != 4) return fail("A command path is <link path>/<command>.");
  const std::string cmd = p.segs[3].name;
  const LinkId id = fromSegments(d, p);
  if (!id) return fail("No such modulation link.");
  LinkView v;
  find(d, id, v);
  if (cmd == "remove") return remove(d, id) || fail("It could not be removed.");
  if (cmd == "invert") return setInvert(d, id, !v.invert) || fail("It could not be inverted.");
  if (cmd == "enable") return setEnabled(d, id, true) || fail("It could not be switched on.");
  if (cmd == "disable") return setEnabled(d, id, false) || fail("It could not be switched off.");
  if (cmd == "depth") {
    if (!std::isfinite(arg)) return fail("The depth must be a number from -1 to 1.");
    return setDepth(d, id, static_cast<float>(arg)) || fail("The depth could not be set.");
  }
  return fail("Unknown command \"" + cmd + "\" (remove, invert, enable, disable, depth).");
}

// --- local providers -------------------------------------------------------------------------------------

void registerLocal(const std::string& pluginType, LocalProvider* p) {
  if (p) providers()[pluginType] = p;
  else providers().erase(pluginType);
}

LocalProvider* localProvider(const std::string& pluginType) {
  const auto it = providers().find(pluginType);
  return it == providers().end() ? nullptr : it->second;
}

}  // namespace gl::mod
