// Gridline — FLP export driver: index assignment, project header, plugin
// encoding, automation targets, trailer, report, round trip (J-34).
//
// File layout written (FL 25.2, as the shipped FL 25 projects):
//   project header (199 version … 216)
//   per pattern with notes: 65 index, 224 notes, 223 controller events
//   226 MIDI remote links, 227 automation / controller links
//   channel 0, pattern metadata (65, 193, 150, 157, 158, 164, …), channels 1…
//   arrangements (99, 241, 36, 233 playlist, markers, 238/43/239 tracks)
//   242 ×arrangements, 100 current arrangement, 29 39 40 31 38, 103 insert count
//   inserts (149 42 95 204 236, slots: plugin events + 98, 235 165 166 49 154 147)
//   225 mixer parameters, 133, 243, 47
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include "../I18n.h"
#include "../PluginStandIn.h"
#include "../Lanes.h"
#include "../PluginBrand.h"
#include "../PluginSuite.h"
#include "../Arrangements.h"
#include "../ClipLoop.h"
#include "../Json.h"
#include "../../engine/ClipOps.h"
#include "../../engine/ClipSource.h"
#include "../../engine/DepthStage.h"
#include "../../engine/WarpOps.h"
#include "../../engine/pitch/ScribeLink.h"
#include "../../engine/pitch/ScribeModel.h"
#include "../ClipRate.h"
#include "../Groove.h"
#include "../PluginParams.h"
#include "../Params.h"
#include "../Project.h"
#include "../StageRoomOps.h"
#include "FlpExportInternal.h"
#include "../EffectSlots.h"
#include "FlpWrapper.h"
#include "../SuiteState.h"
#include "../../host/HostedPlugins.h"
#include "../../engine/pitch/ScribeLink.h"
#include "../../engine/pitch/ScribeModel.h"
#include "../../packs/scribe/scribe.h"
#include "../../packs/modulation/modulation.h"  // K-477 H7: the note effects' song-follow settings

namespace gl::flp {

namespace xp {

namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

Bytes words(std::initializer_list<int64_t> v) {
  ByteWriter w;
  for (int64_t x : v) w.u32(static_cast<uint32_t>(x));
  return w.b;
}

}  // namespace

// J-45: FL plugins number their send targets and side inputs by the hosting
// insert's route list (flRouteOutputs / flRouteInputs). A Gridline state that
// names mixer tracks is turned into that numbering before it is encoded
// (a target the track does not route to becomes "none").
PluginState routeIndexed(const Song& s, int track, const PluginState& p) {
  const PluginInfo* pi = findPlugin(p.type);
  if (!pi || track < 0) return p;
  PluginState q = p;
  auto at = [&](int k) -> float& { return q.params[static_cast<size_t>(k)]; };
  auto has = [&](int k) { return k >= 0 && static_cast<size_t>(k) < q.params.size(); };
  if (pi->routeModeParam >= 0 && has(pi->routeModeParam) && at(pi->routeModeParam) < 0.5f) {
    const std::vector<int> outs = flRouteOutputs(s, track);
    std::vector<int> params = pi->sendParams;
    if (p.type == "gl.send") params.push_back(0);
    for (int k : params) {
      if (!has(k)) continue;
      const int to = static_cast<int>(std::lround(at(k)));
      int n = 0;
      for (size_t r = 1; r < outs.size() && to >= 0; ++r)
        if (outs[r] == to) n = static_cast<int>(r);
      at(k) = static_cast<float>(n);
    }
    at(pi->routeModeParam) = 1.0f;
  }
  if (has(pi->sideInParam) && at(pi->sideInParam) < 0) {  // the track's sidechain: its first sidechain-only source
    const std::vector<int> ins = flRouteInputs(s, track);
    int n = 0;
    for (size_t r = 1; r < ins.size() && n == 0; ++r)
      for (const Send& snd : s.mixer[static_cast<size_t>(ins[r])].sends)
        if (snd.sidechain && s.mixerIndex(snd.to) == track) n = static_cast<int>(r);
    at(pi->sideInParam) = static_cast<float>(n);
  }
  return q;
}

// ------------------------------------------------------------ indices

void Exporter::assignIndices() {
  forEachArrangementClip(s, [&](const Clip& c) {
    if (c.kind == ClipKind::Audio && s.channel(c.source)) audioChannels.insert(c.source);
  });
  for (const Channel& c : s.channels)
    if (c.audioClip && c.plugin.type == "gl.sampler") audioChannels.insert(c.id);  // J-39: clip sources without clips
  // Channels + automation clips, ordered by their FL index when the rack
  // order still agrees with it (an unchanged import keeps FL's numbering).
  struct Item {
    Chan c;
    double key;
  };
  std::vector<Item> items;
  bool rackOk = true;
  int lastOrig = -1;
  std::vector<int> orig(s.channels.size(), -1);
  for (size_t i = 0; i < s.channels.size(); ++i) {
    orig[i] = originIndex(origin(originKey("ch", s.channels[i].id)));
    if (orig[i] >= 0) {
      if (orig[i] <= lastOrig) rackOk = false;
      lastOrig = orig[i];
    }
  }
  double prev = -1;
  for (size_t i = 0; i < s.channels.size(); ++i) {
    if (movedSlot(s.channels[i]).second >= 0) continue;  // J-205: written into its mixer slot instead
    double key;
    if (!rackOk) key = static_cast<double>(i);
    else if (orig[i] >= 0) key = orig[i];
    else key = prev + 1e-3;
    prev = key;
    items.push_back({{false, s.channels[i].id}, key});
  }
  for (size_t i = 0; i < s.automations.size(); ++i) {
    const int o = originIndex(origin(originKey("auto", s.automations[i].id)));
    const double key = rackOk && o >= 0 ? o : 1e7 + (o >= 0 ? o : 1e6 + static_cast<double>(i));
    items.push_back({{true, s.automations[i].id}, key});
  }
  std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.key < b.key; });
  for (size_t k = 0; k < items.size(); ++k) {
    chans.push_back(items[k].c);
    (items[k].c.automation ? im.automation : im.channel)[items[k].c.id] = static_cast<int>(k);
  }
  // Patterns: FL indices kept while they still increase in list order.
  bool patOk = true;
  int last = 0;
  std::vector<int> po;
  for (const auto& p : s.patterns) {
    const int o = originIndex(origin(originKey("pat", p.id)));
    po.push_back(o);
    if (o <= last) patOk = false;
    else last = o;
  }
  int next = 1;
  for (size_t i = 0; i < s.patterns.size(); ++i) {
    const int idx = patOk ? po[i] : next;
    next = idx + 1;
    patterns.push_back({idx, s.patterns[i].id});
    im.pattern[s.patterns[i].id] = idx;
  }
  for (size_t i = 0; i < s.mixer.size(); ++i) im.insert[s.mixer[i].id] = static_cast<int>(i);
  // Inserts written: the original count (FL 25: event 103; older FL: 127),
  // else FL's default mixer (master + 16 + the current one).
  int count = std::max<int>(static_cast<int>(s.mixer.size()) + 1, 18);
  if (o.useOrigin && !s.flOrigin.empty()) {
    const EventList cur = origin("mxcur");
    const int ci = originIndex(cur);
    if (ci >= 0) count = std::max<int>(static_cast<int>(s.mixer.size()) + 1, ci + 1);
  }
  insertCount = count;
}

// ------------------------------------------------------------ plugins

bool Exporter::hasFlPlugin(const PluginState& p, ObjectId owner, int slot) const {
  if (p.empty()) return false;
  const EventList orig = origin(pluginKey(owner, slot));
  if (!orig.empty() && originTypeMatches(orig, p.type)) return true;
  // Encoded already: what the encoder made of it (J-39: FL plugins that are
  // no native home of the type are written only when they are exact).
  if (auto it = pluginCache.find({owner, slot}); it != pluginCache.end()) return it->second.flPlugin;
  for (const auto& e : enc::encoders()) {
    if (!(e.glType == p.type || (e.glType == "*hosted" && isHostedType(p.type)))) continue;
    if (e.accepts && !e.accepts(p)) continue;
    if (e.nativeRank >= 0 || e.defaults) return true;
  }
  return false;
}

Exporter::PluginOut Exporter::encodePlugin(const PluginState& p, ObjectId owner, int slot, bool generator, const std::string& where) {
  const auto key = std::make_pair(owner, slot);
  if (auto it = pluginCache.find(key); it != pluginCache.end()) return it->second;
  PluginOut out;
  const EventList orig = stripPseudo(origin(pluginKey(owner, slot)));
  const bool fromOrigin = !orig.empty() && originTypeMatches(origin(pluginKey(owner, slot)), p.type);
  std::string oName;
  Bytes oState, oWrapper;
  bool oHasState = false;
  if (fromOrigin)
    for (const auto& e : orig) {
      if (e.id == 201) oName = e.view().text();
      if (e.id == 213) oState = e.data, oHasState = true;
      if (e.id == 212) oWrapper = e.data;
      if (e.id == 203 || e.id == 155 || e.id == 128 || e.id == 41) out.extras.push_back(e);
    }
  const auto host = slot >= 0 ? im.insert.find(owner) : im.insert.end();
  const PluginState q = host != im.insert.end() ? routeIndexed(s, host->second, p) : p;
  enc::EncodeContext pec = ec;
  pec.channel = generator;
  enc::Result r = enc::encode(q, oName, oHasState ? &oState : nullptr, pec);
  // J-81: a mixer slot holds FL effects only; FL reports an instrument there
  // (e.g. Dashboard for a control surface) as an error while loading.
  if (!generator && r.quality != enc::Result::None) {
    const enc::Encoder* used = enc::findEncoder(r.flName, q.type);
    if (used && used->generator) {
      r = enc::Result{};
      r.note = "its FL counterpart is an instrument, which a mixer slot cannot hold";
    } else if (r.flName.rfind("VFX ", 0) == 0) {
      // FL's VFX note plugins run only inside Patcher (FL never stores one in
      // an insert); FL reports one in a mixer slot as an error reading the file.
      r = enc::Result{};
      r.note = "its FL counterpart is a VFX note plugin, which runs only inside Patcher";
    }
  }
  ExportReport::Plugin rp{where, p.type, r.flName, enc::qualityName(r.quality), r.note};
  if (r.quality == enc::Result::None || r.flName.empty()) {
    out.flPlugin = false;
    if (!generator) {  // effect placeholder: a neutral FL effect named after the Gridline plugin
      out.flPlugin = true;
      out.flName = "Fruity Balance";
      out.hasState = true;
      out.state = words({0, 256});
      const PluginInfo* info = findPlugin(p.type);
      out.extras = {RawEvent{203, utf16z("[Gridline] " + (info ? info->name : p.type))}};
      rp.flName = out.flName;
      rp.note = std::string(r.note.rfind("its FL counterpart", 0) == 0 ? r.note + "; " : "no FL plugin; ") +
                "neutral placeholder (Fruity Balance at unity) named after it";
    }
    rp.quality = "placeholder";
  } else {
    out.flPlugin = true;
    out.flName = r.flName;
    out.hasState = r.hasState;
    out.state = r.state;
    if (r.quality == enc::Result::Approx) {
      const PluginInfo* info = findPlugin(p.type);
      std::string t;
      for (int k : r.mismatched) {
        if (t.size() > 160) {
          t += ", …";
          break;
        }
        t += (t.empty() ? "" : ", ") + (info && k >= 0 && static_cast<size_t>(k) < info->params.size() ? info->params[static_cast<size_t>(k)].name : "#" + std::to_string(k));
      }
      if (r.dataMismatch) t += (t.empty() ? "" : ", ") + std::string("data");
      rp.note = (rp.note.empty() ? "" : rp.note + "; ") + "not exact: " + t;
    }
    if (r.quality == enc::Result::Defaults) rp.note = (rp.note.empty() ? "" : rp.note + "; ") + "written without settings (FL loads its defaults)";
  }
  // Plugin host record (event 212). For a mixer effect its first two words are
  // the FL insert and slot: on project load FL takes the slot to load into from
  // them, not from the event's position (J-81: written as insert 0, every effect
  // was loaded over the master's slots and FL hung loading the project).
  constexpr uint32_t kFlInserts = 127;  // master + 126 inserts (higher: FL's own sentinels, kept)
  const int flInsert = host != im.insert.end() ? host->second : 0;
  out.wrapper = !oWrapper.empty() && out.flName == oName ? oWrapper
                : generator ? words({0, 0, 2, 0, 0x150, 0, 0, 0, 0, 0, 0, 0, 0})
                            : words({flInsert, slot, 2, 0, 0x140, 0, 0, 0, 0, 0, 0, 0, 0});
  // An FL-written record of a track that has moved since: follow it.
  if (slot >= 0 && out.wrapper.size() >= 8 && getU32(out.wrapper, 0) < kFlInserts && static_cast<int>(getU32(out.wrapper, 0)) != flInsert)
    putU32(out.wrapper, 0, static_cast<uint32_t>(flInsert));
  reportPlugin(rp, owner, slot);
  if (out.flPlugin) {
    PluginMapping m;
    if (enc::decodeState(out.flName, out.hasState ? out.state : Bytes{}, m, ec)) {
      // K-132: a plugin that is not installed here reads back as its stand-in (Mini, Plasma,
      // Tideline), but the song holds the plugin itself and its automation is on the plugin's own
      // parameters: FL's index maps to those (on their own 0..1 scale), not to the stand-in's.
      WrapperInfo w;
      if (isHostedType(p.type) && !findPlugin(p.type) && standin::isStandIn(m.state) && standin::originalState(m.state).type == p.type &&
          out.hasState && parseWrapper(out.state.data(), out.state.size(), w)) {
        const standin::Family fam = standin::familyOf(p.type, w.name, w.vendor);
        const std::vector<uint32_t> ids = w.paramIds;
        const bool byIndex = w.format != WrapperInfo::Vst3;  // VST2 / AU: FL index = parameter id
        const std::string type = p.type;
        m.param = [fam, ids, byIndex, type](int fl) {
          if (fl < 0) return -1;
          const uint32_t id = byIndex ? static_cast<uint32_t>(fl) : (static_cast<size_t>(fl) < ids.size() ? ids[static_cast<size_t>(fl)] : 0xFFFFFFFFu);
          return standin::paramIndexOfId(fam, type, id);
        };
        m.value = nullptr;
        m.rawNorm = nullptr;
      }
      writtenPlugins[key] = std::move(m);
    }
  }
  pluginCache[key] = out;
  return out;
}

void Exporter::reportPlugin(ExportReport::Plugin rp, ObjectId owner, int slot) {
  const StandIn* si = standIns ? standIns->find(owner, slot) : nullptr;
  if (si) {
    rp.glType = si->glType;
    if (si->action == "neutral" || si->action == "unused") {
      rp.quality = si->action == "unused" ? "unused" : "placeholder";
      rp.note = si->note;
    } else {
      rp.quality = si->action;  // mapped / rendered
      // K-570: a Suite plugin is named itself, not FL's wrapper that hosts it
      if (const suite::Member* m = si->action == "suite" ? suite::findMember(si->glType) : nullptr) rp.flName = m->name;
      if (rp.flName.empty()) rp.flName = si->flName.empty() ? "Sampler" : si->flName;
      rp.note = si->note;
    }
  }
  rep.counts["plugins " + rp.quality]++;
  if (rp.quality == "placeholder" && !si && !rp.glType.empty()) rep.warn(rp.where + ": " + rp.glType + " has no FL equivalent (placeholder)");
  rep.plugins.push_back(rp);
}

void Exporter::encodeAllPlugins() {
  for (const auto& c : s.channels) {
    if (c.plugin.empty() || c.plugin.type == "gl.sampler") continue;
    if (channelType(c) == kPlugin) encodePlugin(c.plugin, c.id, -1, true, "channel '" + c.name + "'");
  }
  for (size_t i = 0; i < s.mixer.size(); ++i) {
    for (size_t k = 0; k < s.mixer[i].slots.size() && k < static_cast<size_t>(kFlSlots); ++k)
      if (!s.mixer[i].slots[k].plugin.empty())
        encodePlugin(s.mixer[i].slots[k].plugin, s.mixer[i].id, static_cast<int>(k), false,
                     "insert " + std::to_string(i) + " slot " + std::to_string(k + 1));
    // K-525: a Gridline track holds up to 50 effects; FL has 10 slots per insert.
    if (const int last = fxslots::lastFilled(s.mixer[i]); last >= kFlSlots)
      rep.warn("insert " + std::to_string(i) + ": the effects in slots " + std::to_string(kFlSlots + 1) + "-" + std::to_string(last + 1) +
               " are left out (FL has " + std::to_string(kFlSlots) + " slots per insert)");
  }
}

// ------------------------------------------------------------ targets

struct Exporter::Resolver {
  File file;
  Song song;
  Report report;
  std::unique_ptr<Context> c;
};

Exporter::Resolver& Exporter::res() {
  if (resolver) return *resolver;
  resolver = std::make_shared<Resolver>();
  Resolver& r = *resolver;
  r.song = s;
  // K-110: Gridline Suite plugins resolve as the built-ins they carry (their parameters are those).
  auto builtIn = [](PluginState& p) {
    if (!suiteMemberOfType(p.type)) return;
    std::string comp, ctrl;
    PluginState inner;
    if (host::decodeState(p.data, comp, ctrl) && suitestate::parse(comp, inner)) normalizePluginState(inner), p = inner;
  };
  for (auto& c : r.song.channels) builtIn(c.plugin);
  for (auto& t : r.song.mixer)
    for (auto& sl : t.slots) builtIn(sl.plugin);
  r.c = std::make_unique<Context>(r.file, r.song, r.report);
  Context& c = *r.c;
  c.missingHostedByIndex = true;  // K-132: missing plugins written as themselves
  for (const auto& [id, fl] : im.channel) c.channelIds[fl] = id;
  for (const auto& [id, fl] : im.insert) c.insertIds[fl] = id;
  for (const auto& [id, fl] : im.pattern) c.patternIds[fl] = id;
  for (const auto& [id, fl] : im.automation) c.automationIds[fl] = id;
  for (const auto& [key, m] : writtenPlugins) {
    if (key.second < 0) {
      if (int fl = im.ch(key.first); fl >= 0) c.channelPlugins[fl] = m;
    } else if (int ins = im.ins(key.first); ins >= 0) {
      c.slotPlugins[{ins, key.second}] = m;
    }
  }
  return r;
}

bool Exporter::flTarget(ParamId id, uint32_t& target) {
  std::vector<uint32_t> cand;
  if (id.owner == kSongId) {
    if (id.index == static_cast<uint32_t>(SongParam::Tempo)) cand.push_back(0x40000005u);
    if (id.index == static_cast<uint32_t>(SongParam::Swing)) cand.push_back(kFlSwingTarget);  // K-152
  } else if (int ch = im.ch(id.owner); ch >= 0) {
    const uint32_t hi = static_cast<uint32_t>(ch) << 16;
    switch (id.index) {
      case static_cast<uint32_t>(ChannelParam::Volume): cand.push_back(hi | 0x00); break;
      case static_cast<uint32_t>(ChannelParam::Pan): cand.push_back(hi | 0x01); break;
      case static_cast<uint32_t>(ChannelParam::Pitch): cand.push_back(hi | 0x04); break;
      default:
        if (id.index >= kChannelPluginBase && id.index < kNoteFxBase) {
          auto m = writtenPlugins.find({id.owner, -1});
          if (m != writtenPlugins.end() && m->second.param)
            for (int f = 0; f < 8192; ++f)
              if (m->second.param(f) == static_cast<int>(id.index - kChannelPluginBase)) {
                cand.push_back(hi | (0x8000u + static_cast<uint32_t>(f)));
                break;
              }
        }
    }
  } else if (int ins = im.ins(id.owner); ins >= 0) {
    auto mixer = [&](int slot, uint32_t lo) { return (static_cast<uint32_t>((kMixerBase + ins) * 64 + slot) << 16) | lo; };
    const uint32_t ix = id.index;
    if (ix == static_cast<uint32_t>(MixerParam::Volume)) cand.push_back(mixer(0, 0x1FC0));
    else if (ix == static_cast<uint32_t>(MixerParam::Pan)) cand.push_back(mixer(0, 0x1FC1));
    else if (ix == static_cast<uint32_t>(MixerParam::StereoSep)) cand.push_back(mixer(0, 0x1FC2));
    else if (ix >= static_cast<uint32_t>(MixerParam::EqLowGain) && ix <= static_cast<uint32_t>(MixerParam::EqHighGain))
      cand.push_back(mixer(0, 0x1FD0 + ix - static_cast<uint32_t>(MixerParam::EqLowGain)));
    else if (ix >= static_cast<uint32_t>(MixerParam::EqLowFreq) && ix <= static_cast<uint32_t>(MixerParam::EqHighFreq))
      cand.push_back(mixer(0, 0x1FD8 + ix - static_cast<uint32_t>(MixerParam::EqLowFreq)));
    else if (ix >= static_cast<uint32_t>(MixerParam::EqLowQ) && ix <= static_cast<uint32_t>(MixerParam::EqHighQ))
      cand.push_back(mixer(0, 0x1FE0 + ix - static_cast<uint32_t>(MixerParam::EqLowQ)));
    else if (ix >= kSendBase && ix < kSlotBase) cand.push_back(mixer(0, 0x1F40 + (ix - kSendBase)));
    else if (ix >= kSlotBase) {
      const int slot = static_cast<int>((ix - kSlotBase) / kSlotStride), k = static_cast<int>((ix - kSlotBase) % kSlotStride);
      if (slot < kFlSlots) {
        if (k == static_cast<int>(kSlotMix)) cand.push_back(mixer(slot, 0x1F01));
        else if (k == static_cast<int>(kSlotEnable)) cand.push_back(mixer(slot, 0x1F00));
        else if (auto m = writtenPlugins.find({id.owner, slot}); m != writtenPlugins.end() && m->second.param)
          for (int f = 0; f < 8192; ++f)
            if (m->second.param(f) == k) {
              cand.push_back(mixer(slot, 0x8000u + static_cast<uint32_t>(f)));
              break;
            }
      }
    }
  }
  for (uint32_t t : cand) {
    FlTarget ft;
    if (resolveFlTarget(*res().c, t, ft) && ft.id == id) {
      target = t;
      return true;
    }
  }
  return false;
}

double Exporter::glValue(uint32_t target, double v) {
  FlTarget t;
  if (!resolveFlTarget(*res().c, target, t)) return kNaN;
  return t.toNormalized(v);
}

double Exporter::glClipValue(uint32_t target, double v) {
  FlTarget t;
  if (!resolveFlClipTarget(*res().c, target, t)) return kNaN;
  return t.toNormalized(v);
}

namespace {
double flValueOn(const FlTarget& t, double norm);
}

double Exporter::flValue(uint32_t target, double norm) {
  FlTarget t;
  if (!resolveFlTarget(*res().c, target, t)) return kNaN;
  return flValueOn(t, norm);
}

double Exporter::flClipValue(uint32_t target, double norm) {
  FlTarget t;
  if (!resolveFlClipTarget(*res().c, target, t)) return kNaN;
  return flValueOn(t, norm);
}

namespace {
double flValueOn(const FlTarget& t, double norm) {
  auto f = [&](double v) { return t.toNormalized(v); };
  const double a0 = f(0), a1 = f(1);
  if (!std::isfinite(a0) || !std::isfinite(a1)) return kNaN;
  if (static_cast<float>(a0) == static_cast<float>(norm)) return 0;
  if (static_cast<float>(a1) == static_cast<float>(norm)) return 1;
  double best = 0, bestErr = std::fabs(a0 - norm);
  if (std::fabs(a1 - norm) < bestErr) best = 1, bestErr = std::fabs(a1 - norm);
  if (a0 != a1) {  // monotonic laws: bisection
    const bool inc = a1 > a0;
    double lo = 0, hi = 1;
    for (int it = 0; it < 80; ++it) {
      const double m = 0.5 * (lo + hi), v = f(m);
      if (!std::isfinite(v)) break;
      if (std::fabs(v - norm) < bestErr) best = m, bestErr = std::fabs(v - norm);
      if (static_cast<float>(v) == static_cast<float>(norm)) return m;
      if ((v < norm) == inc) lo = m;
      else hi = m;
    }
  }
  if (bestErr > 1e-6)  // other shapes: scan
    for (int i = 0; i <= 1024; ++i) {
      const double v = f(i / 1024.0);
      if (std::isfinite(v) && std::fabs(v - norm) < bestErr) best = i / 1024.0, bestErr = std::fabs(v - norm);
    }
  return best;
}
}  // namespace

// ------------------------------------------------------------ header / trailer

namespace {
const RawEvent* findIn(const EventList& ev, uint8_t id, int nth = 0) {
  int k = 0;
  for (const auto& e : ev)
    if (e.id == id && k++ == nth) return &e;
  return nullptr;
}
uint32_t buildOf(const std::string& v) {
  const size_t p = v.rfind('.');
  return p == std::string::npos ? 0 : static_cast<uint32_t>(std::strtoul(v.c_str() + p + 1, nullptr, 10));
}
}  // namespace

void Exporter::writeHeader() {
  const EventList proj = origin("proj");
  const EventList pe = stripPseudo(proj);
  const bool same = unchanged(proj, fingerprintProject(s));
  auto pv = [&](uint8_t id, uint32_t d) {
    const RawEvent* e = findIn(pe, id);
    return e ? e->value() : d;
  };
  auto raw = [&](uint8_t id, int nth = 0) { return findIn(pe, id, nth); };
  w.ascii(199, o.version);
  // K-63: the mark tells the importer these samplers carry Gridline's levels, not FL's. A song that
  // came from such a file keeps it; one that came from FL's own file goes out as FL's.
  const uint32_t mark = flNativeExportBuild(o.version);
  const bool fromFl = o.useOrigin && !s.flOrigin.empty() && pv(159, 0) != mark;
  w.dword(159, mark != 0 && !fromFl ? mark : buildOf(o.version));
  w.dword(169, pv(169, 7));
  if (const RawEvent* e = raw(172)) w.raw(*e);
  w.byte(37, pv(37, 1));
  w.dword(156, static_cast<uint32_t>(std::lround(s.tempo * 1000.0)));
  {
    uint32_t cur = pv(67, 1);
    bool ok = false;
    for (const auto& [idx, id] : patterns) ok = ok || static_cast<uint32_t>(idx) == cur;
    if (!ok) cur = patterns.empty() ? 1 : static_cast<uint32_t>(patterns.front().first);
    w.word(67, cur);
  }
  w.byte(9, pv(9, 0));
  {  // K-151: FL has one swing amount; a swing preset's groove stays in the Gridline project
    bool exact = true;
    const double sw = groove::flSwing(s, &exact);
    if (!exact)
      rep.warn("swing" + (s.groove.preset.empty() ? std::string() : " preset '" + s.groove.preset + "'") +
               ": FL Studio has one swing amount, so the groove's own timing and accents are kept in the Gridline project only");
    w.word(11, static_cast<uint32_t>(std::clamp(std::lround(sw * 128.0), 0L, 128L)));
  }
  w.word(80, static_cast<uint32_t>(static_cast<uint16_t>(static_cast<int16_t>(std::lround(s.masterPitch * 100.0)))));
  w.byte(17, static_cast<uint32_t>(s.timeSigNum));
  w.byte(18, static_cast<uint32_t>(s.timeSigDen));
  w.byte(35, pv(35, 1));
  w.byte(23, pv(23, 0));
  {  // J-43: per-project automatic crossfades (the original byte when it says the same)
    const uint32_t ox = pv(44, 1);
    w.byte(44, (ox != 0) == s.autoCrossfades ? ox : (s.autoCrossfades ? 1u : 0u));
  }
  w.byte(30, pv(30, 1));
  w.byte(10, pv(10, 0));
  auto text = [&](uint8_t id, const std::string& v) {
    if (same)
      if (const RawEvent* e = raw(id)) {
        w.raw(*e);
        return;
      }
    w.text(id, v);
  };
  text(194, s.info.title == "Imported project" && same ? "" : s.info.title);
  text(206, s.info.genre);
  text(207, s.info.author);
  w.dword(167, pv(167, 0));
  if (const RawEvent* e = raw(202)) w.raw(*e);
  else w.text(202, "");
  if (same && raw(198) && !raw(195)) {
    w.raw(*raw(198));
  } else {
    text(195, s.info.comments);
  }
  if (!s.info.url.empty() || (same && raw(197))) text(197, s.info.url);
  if (const RawEvent* e = raw(172, 1)) w.raw(*e);
  if (same && raw(237)) {
    w.raw(*raw(237));
  } else {
    ByteWriter b;
    b.f64(s.info.created > 0 ? static_cast<double>(s.info.created) / 86400.0 + 25569.0 : 0.0);
    b.f64(static_cast<double>(s.info.workTime) / 86400.0);
    w.data(237, b.b);
  }
  if (s.channelGroups.empty()) w.text(231, "Unsorted");
  for (size_t i = 0; i < s.channelGroups.size(); ++i) {
    const RawEvent* e = same ? raw(231, static_cast<int>(i)) : nullptr;
    if (e) w.raw(*e);
    else w.text(231, s.channelGroups[i]);
  }
  w.dword(146, pv(146, 0xFFFFFFFFu));
  if (const RawEvent* e = raw(216)) w.raw(*e);
  else w.data(216, {});
}

void Exporter::writeTrailer() {
  const EventList pe = stripPseudo(origin("proj"));
  auto pv = [&](uint8_t id, uint32_t d) {
    const RawEvent* e = findIn(pe, id);
    return e ? e->value() : d;
  };
  w.dword(133, pv(133, 1227));
  if (const RawEvent* e = findIn(pe, 243)) w.raw(*e);
  else w.data(243, words({-2, 0}));
  w.byte(47, pv(47, 0));
}

// ------------------------------------------------------------ links

void Exporter::writeLinks() {
  // 226 MIDI remote links: as imported while the links are unchanged, else
  // the Gridline links (plus the imported links to "the focused channel",
  // which Gridline does not keep).
  const EventList lo = origin("links");
  const EventList le = stripPseudo(lo);
  if (unchanged(lo, fingerprintLinks(s, im)) && !le.empty()) {
    for (const auto& e : le) w.raw(e);
  } else {
    for (const auto& e : le) {
      FlRemoteLink r;
      if (decodeRemoteLink(e.view(), r) && (r.focused() || !r.midi())) w.raw(e);
    }
    for (const auto& l : s.links) {
      if (l.action != RemoteAction::None) continue;
      uint32_t target = 0;
      if (!flTarget(ParamId{l.owner, l.index}, target)) {
        rep.counts["MIDI remote links without FL target"]++;
        continue;
      }
      int control = l.cc;
      switch (l.source) {
        case RemoteSource::CC: control = l.cc; break;
        case RemoteSource::ChannelPressure: control = 253; break;
        case RemoteSource::KeyPressure: control = 254; break;
        case RemoteSource::PitchBend: control = 255; break;
        case RemoteSource::Note: control = 256 + l.cc; break;
        default: control = -1; break;
      }
      if (control < 0) {
        rep.counts["MIDI remote links without FL source"]++;
        continue;
      }
      static const int kMode[4] = {0, 1, 2, 3};
      const uint32_t src = (static_cast<uint32_t>(l.port >= 0 ? l.port + 1 : 0) << 22) |
                           (static_cast<uint32_t>(std::max(0, l.midiChannel) & 0xF) << 16) | static_cast<uint32_t>(control);
      ByteWriter b;
      b.u32(src);
      b.u32(0);
      b.u32(target);
      b.u32(4u | (static_cast<uint32_t>(kMode[static_cast<int>(l.button) & 3]) << 8));
      b.u32(0x1D5);
      w.data(226, b.b);
      rep.counts["MIDI remote links"]++;
    }
  }
  // 227: automation clip targets (one per clip, in FL channel order).
  for (size_t fl = 0; fl < chans.size(); ++fl) {
    if (!chans[fl].automation) continue;
    const AutomationClip* a = s.automation(chans[fl].id);
    if (!a) continue;
    const EventList orig = origin(originKey("auto", a->id));
    std::vector<const RawEvent*> old;
    for (const auto& e : orig)
      if (e.id == 227) old.push_back(&e);
    uint32_t target = 0;
    const bool has = a->owner != kNoId && flTarget(ParamId{a->owner, a->index}, target);
    if (unchanged(orig, fingerprintAutomation(*a, im)) && !old.empty()) {
      for (const RawEvent* e : old) {  // the source channel index is rewritten
        RawEvent r = *e;
        putU16(r.data, 2, static_cast<uint32_t>(fl));
        w.raw(r);
      }
      continue;
    }
    if (!has) {
      if (a->owner != kNoId) rep.warn("automation '" + a->name + "': its target has no FL equivalent (written without a link)");
      continue;
    }
    Bytes b = old.empty() ? words({0, 0, 0, 8, 0x1D5}) : old.front()->data;
    if (b.size() < 12) b.resize(20, 0);
    putU16(b, 0, 0);
    putU16(b, 2, static_cast<uint32_t>(fl));
    putU32(b, 8, target);
    w.data(227, b);
  }
  // 227 with an output source: internal controller links.
  const EventList mo = origin("modlinks");
  if (unchanged(mo, fingerprintModLinks(s, im))) {
    for (const auto& e : stripPseudo(mo)) w.raw(e);
  } else {
    for (const auto& l : s.modLinks) {
      uint32_t target = 0;
      if (l.sourceSlot == kLayerMacroSlot) {  // K-169: FL layers have no macros
        rep.counts["layer macro links not written"]++;
        continue;
      }
      if (l.isLfo()) {  // K-476 R14: nor a modulation board
        rep.counts["modulation board links not written (kept in the Gridline project)"]++;
        continue;
      }
      if (!flTarget(ParamId{l.owner, l.index}, target)) {
        rep.counts["controller links without FL target"]++;
        {
          auto m = writtenPlugins.find({l.owner, -1});
          std::string why = m == writtenPlugins.end() ? " (no written plugin)" : !m->second.param ? " (" + m->second.flName + ": no parameter map)" : " (" + m->second.flName + ")";
          rep.warn("controller link to " + paramDisplayName(s, ParamId{l.owner, l.index}) + ": no FL target" + why);
        }
        continue;
      }
      uint32_t src;
      if (l.sourceSlot < 0) {
        const int fl = im.ch(l.sourceOwner);
        if (fl < 0) continue;
        src = static_cast<uint32_t>(fl);
      } else {
        const int ins = im.ins(l.sourceOwner);
        if (ins < 0) continue;
        src = static_cast<uint32_t>((kMixerBase + ins) * 64 + l.sourceSlot);
      }
      ByteWriter b;
      b.u16(0x8000u | static_cast<uint32_t>(l.sourceOutput));
      b.u16(src);
      b.u32(0);
      b.u32(target);
      b.u32(8);
      b.u32(0x1D5);
      w.data(227, b.b);
      if (l.curve != ModCurve::Linear || l.min != 0 || l.max != 1 || l.smoothMs != 0 || l.mode != kModAbsolute || l.invert ||
          !l.curveShape.isDefault())
        rep.counts["controller links: mapping curve / range not written"]++;
    }
  }
}

}  // namespace xp

// ------------------------------------------------------------ driver

namespace {
bool exportPrepared(const Song& song, const StandInResult* standIns, Bytes& out, ExportReport& rep, const ExportOptions& opt);

// K-114: FL loops per pattern (its loop mode) and never loops an audio clip;
// Gridline loops per clip. On the copy that is written: each pattern takes the
// mode its clips play (patternLoopMode); a clip that plays otherwise is written
// as what it plays: a looping clip of a pattern that does not loop as one clip
// per pass, a clip that does not loop, of a pattern that does, cut at the
// pattern's end (the rest was silent). A looping audio clip: one clip per pass;
// K-140: so is a looping cut clip (its own loop, Clip::loopLength).
void writeClipLoopsAsFl(Song& s, ExportReport& rep) {
  for (Pattern& p : s.patterns) p.loop = patternLoopMode(s, p);
  TempoMap tm;
  tm.build(s);
  auto fix = [&](std::vector<Clip>& list) {
    std::vector<Clip> out;
    out.reserve(list.size());
    for (const Clip& c : list) {
      if (c.kind == ClipKind::Audio && c.loop) {
        const std::vector<Clip> passes = audioLoopPasses(s, c, tm);
        for (size_t k = 0; k < passes.size(); ++k) {
          Clip x = passes[k];
          if (k > 0) x.id = s.allocateId();
          out.push_back(x);
        }
        rep.counts["looping audio clips (written pass by pass)"]++;
        continue;
      }
      if (c.kind != ClipKind::Audio && c.loop && c.loopLength > 0) {  // K-140: a cut clip's loop: repeated clips of its cut length
        for (const ClipPass& ps : clipPasses(s, c)) {
          Clip x = c;
          if (ps.index > 0) x.id = s.allocateId();
          x.start = c.start + ps.at;
          x.length = ps.len;
          x.offset = ps.content;
          x.loop = false;
          x.loopStart = x.loopLength = 0;
          out.push_back(x);
        }
        rep.counts["looping cut clips (written pass by pass)"]++;
        continue;
      }
      const Pattern* p = c.kind == ClipKind::Pattern ? s.pattern(c.pattern) : nullptr;
      if (!p || !clipPastContent(s, c) || c.loop == p->loop) {
        out.push_back(c);
        continue;
      }
      const Tick pl = std::max<Tick>(1, s.patternContentLength(*p));
      if (!c.loop) {  // its pattern loops in FL: the clip ends where its content does
        Clip x = c;
        if (c.offset < pl) x.length = pl - c.offset;
        out.push_back(x);
        rep.counts["pattern clips cut at their pattern's end (it loops in FL)"]++;
        continue;
      }
      const std::vector<ClipPass> passes = clipPasses(s, c);
      for (const ClipPass& ps : passes) {
        Clip x = c;
        if (ps.index > 0) x.id = s.allocateId();
        x.start = c.start + ps.at;
        x.length = ps.len;
        x.offset = ps.content;
        x.loop = false;
        out.push_back(x);
      }
      rep.counts["looping pattern clips (written pass by pass)"]++;
    }
    list = std::move(out);
  };
  fix(s.playlist);
  for (Arrangement& a : s.arrangements) fix(a.playlist);
}

// K-85: FL has no warp markers for audio clips: a warped clip is written as
// what it plays, one clip per section between its markers, each stretched to
// its section's length (the clip's own stretch times the section's), grouped,
// with the clip's fades at its outer edges only.
void writeWarpsAsFl(Song& s, ExportReport& rep) {
  TempoMap tm;
  tm.build(s);
  auto fix = [&](std::vector<Clip>& list) {
    std::vector<Clip> out;
    out.reserve(list.size());
    for (const Clip& c : list) {
      const std::vector<WarpPoint> w = c.kind == ClipKind::Audio ? clipWarp(s, c) : std::vector<WarpPoint>();
      const Channel* ch = c.kind == ClipKind::Audio ? s.channel(c.source) : nullptr;
      if (w.empty() || !ch) {
        Clip x = c;
        x.warp.clear();  // (markers that move nothing)
        out.push_back(x);
        continue;
      }
      const Tick end = c.start + s.clipLength(c);
      std::vector<Tick> cuts{c.start};
      for (const WarpMarkerView& v : warpMarkerViews(s, c, tm)) {
        const Tick t = static_cast<Tick>(std::llround(v.tick));
        if (t > cuts.back() && t < end) cuts.push_back(t);
      }
      cuts.push_back(end);
      const ClipRate r = clipRate(*ch, c);
      const double secPerTick = c.syncBpm > 0 ? 60.0 / (c.syncBpm * s.ppq) / r.timeFactor : 0.0;
      const ObjectId group = c.group != kNoId ? c.group : (cuts.size() > 2 ? s.allocateId() : kNoId);
      for (size_t k = 0; k + 1 < cuts.size(); ++k) {
        const double s0 = clipSourceAt(s, c, tm, static_cast<double>(cuts[k]));
        const double s1 = clipSourceAt(s, c, tm, static_cast<double>(cuts[k + 1]));
        Clip x = c;
        x.warp.clear();
        if (k > 0) x.id = s.allocateId();
        x.group = group;
        x.start = cuts[k];
        x.length = cuts[k + 1] - cuts[k];
        x.audioStart = k == 0 ? c.audioStart : s0;
        if (k + 2 < cuts.size()) x.audioEnd = s1;
        // The section's source span over its length: its stretch against the clip's own.
        const double played = secPerTick > 0 ? static_cast<double>(x.length) * secPerTick
                                             : (tm.secondsAt(static_cast<double>(cuts[k + 1])) - tm.secondsAt(static_cast<double>(cuts[k]))) * r.speed;
        if (s1 - s0 > 1e-9 && played > 0) x.stretch = std::clamp(c.stretch * played / (s1 - s0), 0.0625, 16.0);
        if (k > 0) x.fadeIn = 0, x.fadeInManual = true, x.fadeInTension = 0;
        if (k + 2 < cuts.size()) x.fadeOut = 0, x.fadeOutManual = true, x.fadeOutTension = 0;
        out.push_back(x);
      }
      rep.counts["warped audio clips (written as one stretched clip per section)"]++;
      if (r.resample) rep.counts["warped audio clips on a channel that resamples: the sections change pitch in FL"]++;
    }
    list = std::move(out);
  };
  fix(s.playlist);
  for (Arrangement& a : s.arrangements) fix(a.playlist);
}
}

// Stage depth (MixerTrack::depth): FL has no depth, so a track's static depth is written as
// what it does: the fader lower by the distance gain, the air shelf in the strip EQ's high band
// when that band is unused, the side narrowed, and a depth send as a plain send at its level
// for that depth. Depth automation and links are not carried over (reported).
static void writeDepthAsFl(Song& s, ExportReport& rep) {
  const uint32_t di = static_cast<uint32_t>(MixerParam::Depth), fi = static_cast<uint32_t>(MixerParam::Focus);
  if (s.panLaw != PanLaw::Balance) rep.counts["mixer: the Stage pan law written as plain pans"]++;
  if (!s.stageRooms.empty()) rep.counts["mixer: Stage rooms written as plain tracks (room width left out)"]++;
  for (MixerTrack& m : s.mixer) {
    const StageSettings& room = roomops::roomAt(s, roomops::trackRoom(s, m));  // K-224: each track's own room
    const double k = depth::strengthK(room.depthStrength);
    const bool on = room.hasRoom();  // with no room, distance and focus are not heard: nothing to write
    if (on && m.focus != 0) {
      rep.counts["mixer: track focus left out"]++;
    }
    for (Send& sd : m.sends) {  // the room send at its level for this distance and focus
      if (on && sd.stageRoom && !sd.sidechain)
        sd.level = static_cast<float>(std::min(1.25, sd.level * depth::roomScale(m.depth, m.focus, k, room.frontQuiet)));
      sd.stageRoom = false;
    }
    m.focus = 0;
    if (on && m.depth > 0) {
      const double d = m.depth;
      m.volume = static_cast<float>(std::min(1.25, m.volume * std::sqrt(depth::gain(d, k))));
      if (m.eqGain[2] == 0.0f) {
        m.eqGain[2] = static_cast<float>(depth::shelfDb(d));
        m.eqFreq[2] = static_cast<float>(depth::shelfHz(d));
        m.eqQ[2] = kStripEqDefQ;
      } else {
        rep.counts["mixer: depth high shelf left out (the track's high EQ band is in use)"]++;
      }
      m.stereoSep = static_cast<float>(std::clamp((1.0 + m.stereoSep) * depth::narrow(d) - 1.0, -1.0, 1.0));
      rep.counts["mixer: track depth written as level, EQ and width"]++;
    }
    m.depth = 0;
  }
  int autos = 0;
  auto isDepth = [&](ObjectId owner, uint32_t index) { return (index == di || index == fi) && s.mixerTrack(owner) != nullptr; };
  for (const AutomationClip& a : s.automations) autos += isDepth(a.owner, a.index);
  for (const Pattern& p : s.patterns)
    for (const auto& lane : p.automation) autos += isDepth(lane.owner, lane.index);
  for (const ModLink& l : s.modLinks) autos += isDepth(l.owner, l.index);
  for (const ControllerLink& l : s.links) autos += isDepth(l.owner, l.index);
  if (autos) rep.counts["mixer: distance and focus automation and links not carried over"] += autos;
}

// K-477 H7: which setting of this plugin state follows the song's chords or key, as a SongFollow bit (0 = none; Key from not Own, an arpeggio's notes from the
// chord lane, the chord generator's lane chord, Key Remap's key from the song)? FL Studio has no chord lane.
namespace {
unsigned followsSong(const PluginState& p) {
  namespace md = packs::modulation;
  auto at = [&](int i) { return i >= 0 && static_cast<size_t>(i) < p.params.size() ? std::lround(p.params[static_cast<size_t>(i)]) : 0L; };
  if (p.type == "gl.arp") return at(md::ArNotesFrom) != 0 ? kFollowNotesFrom : 0u;
  if (p.type == "gl.chord") return at(md::ChType) == md::kChLaneChord ? kFollowLaneChord : 0u;
  if (p.type == "gl.keymap") return at(md::KmSource) != 0 ? kFollowKeyFrom : 0u;
  const PluginInfo* info = p.type.empty() ? nullptr : findPlugin(p.type);
  return info && info->keyFromParam >= 0 && at(info->keyFromParam) != 0 ? kFollowKeyFrom : 0u;
}

// A Scribe channel's model takes its key from the song (its "fromSong", not a parameter).
bool scribeFollowsSong(const PluginState& p) {
  if (p.type != "gl.scribe" || p.model.empty()) return false;
  Json j;
  pitch::scribe::Model m;
  return jsonParse(p.model, j) && pitch::scribe::fromJson(j, m) && m.g.fromSong;
}

}  // namespace

std::string songFollowLine(int n, unsigned names, bool translated) {
  static constexpr std::pair<unsigned, const char*> kNames[] = {{kFollowKeyFrom, i18n::N_("Key from")}, {kFollowNotesFrom, i18n::N_("Notes from")},
                                                                {kFollowLaneChord, i18n::N_("Lane chord")}, {kFollowScribeKey, i18n::N_("Scribe's key from the song")}};
  std::string list;  // K-570: only the settings that are there, each once
  for (const auto& [bit, name] : kNames)
    if (names & bit) list += std::string(list.empty() ? "" : ", ") + (translated ? i18n::tr(name) : name);
  // K-538: two whole sentences, so a catalogue words each form on its own
  static constexpr const char* one = i18n::N_("%d setting follows the song's chords or key (%s). "  // count-ok: through i18n::plural below
                                              "FL Studio has no chord lane, so it is kept in the Gridline project only.");
  static constexpr const char* other = i18n::N_("%d settings follow the song's chords or key (%s). "  // count-ok: through i18n::plural below
                                                "FL Studio has no chord lane, so they are kept in the Gridline project only.");
  if (translated) return i18n::plural(n, one, other, list);
  std::string form = n == 1 ? one : other;
  if (const size_t at = form.find("%s"); at != std::string::npos) form.replace(at, 2, list);
  return std::to_string(n) + form.substr(2);  // (both start with %d)
}

void reportSongFollow(const Song& s, ExportReport& rep) {
  int n = 0;
  unsigned names = 0;
  auto count = [&](unsigned bit) { n += bit ? 1 : 0, names |= bit; };
  for (const Channel& c : s.channels) {
    count(scribeFollowsSong(c.plugin) ? unsigned{kFollowScribeKey} : followsSong(c.plugin));
    for (const PluginState& fx : c.noteFx) count(followsSong(fx));
  }
  // K-538 (K-482 row): Scribe's key "from the song" lives in its model (K-477 H5), on a Scribe channel and on every
  // audio clip it is linked to, in every arrangement (all are exported): each counts once
  forEachArrangementClip(s, [&count](const Clip& c) {
    pitch::scribe::Model m;
    if (c.kind == ClipKind::Audio && !c.scribe.empty() && pitch::link::clipModel(c.scribe, m) && m.g.fromSong) count(kFollowScribeKey);
  });
  for (const MixerTrack& t : s.mixer)
    for (const EffectSlot& e : t.slots) count(followsSong(e.plugin));
  if (n > 0) {
    rep.songFollow = n;
    rep.songFollowNames = names;
    rep.warn(songFollowLine(n, names));
  }
}

// K-480 S7: FL has no surround: tracks placed round the circle are reported; each keeps its stereo pan.
static void reportSurroundAsFl(const Song& s, ExportReport& rep) {
  // Q6: FL plays such a file as it chooses; the fold to stereo is Gridline's (whether surround is on or not).
  if (!s.surround.foldFiles.empty())
    rep.counts["samples: 5.1 / 7.1 files played folded to stereo here; the fold is not exported"] +=
        static_cast<int>(s.surround.foldFiles.size());
  if (s.surround.layout == SurroundLayout::Off) return;
  int placed = 0;
  for (const MixerTrack& m : s.mixer) placed += m.placed ? 1 : 0;
  if (placed) rep.counts["mixer: surround positions not exported (each track's stereo pan is kept)"] += placed;
}

bool exportFlp(const Song& song, Bytes& out, ExportReport& rep, const ExportOptions& opt) {
  const SampleCache::FoldScope fold(song.surround.foldFiles);  // K-480 Q6: the files as this song plays them
  reportSongFollow(song, rep);  // K-477 H7: read before the stand-ins replace the plugins
  // J-80: Gridline-only plugins → their stand-ins, on a copy.
  Song work = song;
  standin::restoreAll(work);  // missing Serum / Kickstart: exported as the plugin itself (PluginStandIn.h)
  StandInResult sr;
  StandInOptions so;
  so.sampleDir = opt.renderInstruments ? opt.sampleDir : std::string();
  so.gridlinePlugins = opt.gridlinePlugins;
  so.progress = opt.progress;
  so.cancel = opt.cancel;
  if (!applyStandIns(work, opt, so, sr)) {
    rep.cancelled = sr.cancelled;
    rep.warn(sr.cancelled ? "export cancelled" : "export failed: " + sr.error);
    return false;
  }
  rep.files = sr.files;
  return exportPrepared(work, &sr, out, rep, opt);
}

bool exportFlpWithStandIns(const Song& work, const StandInResult& sr, Bytes& out, ExportReport& rep, const ExportOptions& opt) {
  rep.files = sr.files;
  return exportPrepared(work, &sr, out, rep, opt);
}

namespace {
bool exportPrepared(const Song& prepared, const StandInResult* standIns, Bytes& out, ExportReport& rep, const ExportOptions& opt) {
  const SampleCache::FoldScope fold(prepared.surround.foldFiles);  // (stand-ins made beforehand come in here)
  Song song = prepared;
  // K-255: the FL format has no lanes of their own grid or length: they are written out first.
  if (lanes::needsBurn(song) && lanes::burnSong(song) > 0)
    rep.warn("rows with their own grid or length were written out as plain steps and notes");
  writeClipLoopsAsFl(song, rep);  // K-114
  writeWarpsAsFl(song, rep);      // K-85
  writeDepthAsFl(song, rep);      // Stage depth
  reportSurroundAsFl(song, rep);  // K-480 S7
  xp::Exporter x(song, opt, rep);
  x.standIns = standIns;
  x.ec.tempo = song.tempo;
  x.ec.ppq = song.ppq;
  x.ec.factoryData = opt.factoryData;
  x.ec.projectDir = opt.projectDir;
  x.assignIndices();
  x.encodeAllPlugins();
  x.writeHeader();
  x.writePatternNotes();
  x.writeLinks();
  for (size_t fl = 0; fl < x.chans.size(); ++fl) {
    x.writeChannel(static_cast<int>(fl));
    if (fl == 0) x.writePatternMeta();
  }
  if (x.chans.empty()) x.writePatternMeta();
  x.writeArrangements();
  x.writeMixer();
  x.writeTrailer();
  int channels = 0;
  for (const auto& c : x.chans) channels += !c.automation;
  out = x.w.file(0, static_cast<uint16_t>(x.chans.size()), static_cast<uint16_t>(song.ppq));
  rep.counts["events"] = static_cast<int>(x.w.events().size());
  (void)channels;
  return true;
}
}  // namespace

const char* gridlinePluginsKey(GridlinePlugins m) {
  switch (m) {
    case GridlinePlugins::Suite: return "suite";
    case GridlinePlugins::SuiteWithFallback: return "suite+fallback";
    default: return "render";
  }
}

bool parseGridlinePlugins(const std::string& s, GridlinePlugins& out) {
  if (s == "render") out = GridlinePlugins::Render;
  else if (s == "suite") out = GridlinePlugins::Suite;
  else if (s == "suite+fallback" || s == "fallback") out = GridlinePlugins::SuiteWithFallback;
  else return false;
  return true;
}

std::string defaultSampleDir(const std::string& flpPath) {
  const std::filesystem::path p(flpPath);
  return (p.parent_path() / p.stem()).string();
}

bool exportFlpFile(const Song& song, const std::string& path, ExportReport& rep, const ExportOptions& opt0, std::string* err) {
  ExportOptions opt = opt0;
  {  // J-80: refused before anything is rendered (the sample folder would create a missing folder)
    std::error_code ec;
    const std::filesystem::path parent = std::filesystem::path(path).parent_path();
    if (!parent.empty() && !std::filesystem::is_directory(parent, ec)) {
      if (err) *err = fileWriteError(path, ENOENT);
      return false;
    }
    if (!checkWritableTarget(path, err)) return false;
  }
  if (opt.sampleDir.empty() && opt.renderInstruments) opt.sampleDir = defaultSampleDir(path);
  Bytes b;
  if (!exportFlp(song, b, rep, opt)) {
    if (err) *err = rep.cancelled ? "cancelled" : rep.warnings.empty() ? "export failed" : rep.warnings.back();
    return false;
  }
  // J-78: the shared atomic writer (per-call temp removed on failure, a
  // read-only file kept, a reason the user can act on).
  return writeFileAtomic(path, std::string(b.begin(), b.end()), err);
}

std::string reportText(const ExportReport& rep) {
  std::ostringstream os;
  for (const auto& [k, v] : rep.counts) os << "  " << k << ": " << v << "\n";
  for (const auto& p : rep.plugins)
    if (p.quality != "verbatim" && p.quality != "exact")
      os << "  plugin " << p.where << ": " << pluginDisplayName(p.glType) << " (" << p.glType << ") -> " << (p.flName.empty() ? "-" : p.flName)
         << " [" << p.quality << "] " << p.note << "\n";
  for (const auto& wv : rep.warnings) os << "  warning: " << wv << "\n";
  return os.str();
}

std::string exportSummary(const ExportReport& rep, const std::string& fileName) {
  int rendered = 0, mappedFx = 0, mappedInst = 0, neutral = 0, suitePlugins = 0;
  for (const auto& p : rep.plugins) {
    const PluginInfo* pi = findPlugin(p.glType);
    const bool inst = pi && pi->kind == PluginKind::Generator;
    if (p.quality == "suite") ++suitePlugins;
    else if (p.quality == "rendered") ++rendered;
    else if (p.quality == "mapped") ++(inst ? mappedInst : mappedFx);
    else if (p.quality == "placeholder") ++neutral;
  }
  std::vector<std::string> parts;
  auto n = [](int k, const char* one, const char* many) { return std::to_string(k) + " " + (k == 1 ? one : many); };
  if (suitePlugins) parts.push_back(n(suitePlugins, "Gridline plugin as a Gridline Suite plugin", "Gridline plugins as Gridline Suite plugins"));
  if (rendered) parts.push_back(n(rendered, "Gridline instrument rendered to samples", "Gridline instruments rendered to samples"));
  if (mappedInst) parts.push_back(n(mappedInst, "instrument mapped", "instruments mapped"));
  if (mappedFx) parts.push_back(n(mappedFx, "effect mapped", "effects mapped"));
  if (neutral) parts.push_back(n(neutral, "plugin without FL counterpart", "plugins without FL counterpart"));
  std::string s = "Saved " + fileName;
  for (size_t i = 0; i < parts.size(); ++i) s += (i == 0 ? ": " : ", ") + parts[i];
  return s;
}

}  // namespace gl::flp
