#include "Params.h"
#include <algorithm>
#include <atomic>
#include "I18n.h"
#include "Lfo.h"
#include "SurroundOps.h"

namespace gl {

namespace {

ParamDesc lin(const char* n, const char* u, double mn, double mx, double d) {
  return ParamDesc{n, u, mn, mx, d, ParamKind::Continuous, ParamScale::Linear, {}};
}
ParamDesc tog(const char* n) { return ParamDesc{n, "", 0, 1, 0, ParamKind::Toggle, ParamScale::Linear, {}}; }

// Resolved storage for a ParamId: exactly one pointer is set.
struct Target {
  double* d = nullptr;
  float* f = nullptr;
  bool* b = nullptr;
  int* i = nullptr;
  ParamDesc desc;
};

// Shared resolver for const and non-const access.
bool resolve(Song& s, ParamId id, Target& t) {
  if (id.owner == kSongId) {
    switch (static_cast<SongParam>(id.index)) {
      case SongParam::Tempo: t.d = &s.tempo; t.desc = lin("Tempo", "BPM", 10.0, 522.0, 140.0); return true;
      case SongParam::Swing: t.f = &s.swing; t.desc = lin("Swing", "%", 0, 1, 0); return true;
      case SongParam::MasterPitch: t.f = &s.masterPitch; t.desc = lin("Master pitch", "st", -12, 12, 0); return true;
      case SongParam::GrooveAccent: t.f = &s.groove.accent; t.desc = lin("Groove accents", "%", 0, 1, 1); return true;  // K-152
      default: break;
    }
    if (id.index == 70) {  // K-100: the Pads view's crossfader (perform::kXfadeIndex)
      t.f = &s.perform.xfade;
      t.desc = lin("Crossfader", "", 0, 1, 0.5);
      return true;
    }
    if (id.index >= kLayerMacroBase && id.index < kLayerMacroBase + static_cast<uint32_t>(kPerfMacros)) {  // K-100: performance macros
      LayerMacro& m = s.perform.macros[id.index - kLayerMacroBase];
      t.f = &m.value;
      t.desc = lin("", "%", 0, 1, 0);
      t.desc.name = m.name.empty() ? "Macro " + std::to_string(id.index - kLayerMacroBase + 1) : m.name;
      return true;
    }
    return false;
  }
  if (Channel* c = s.channel(id.owner)) {
    if (isChannelCc(id.index)) {
      const int cc = static_cast<int>(id.index - kChannelCcBase);
      for (ChannelCc& x : c->midiCc)
        if (x.cc == cc) {
          t.f = &x.value;
          t.desc = lin("", "", 0, 127, 0);
          t.desc.name = midiCcName(cc);
          return true;
        }
      return false;
    }
    if (id.index >= kNoteFxBase) {
      uint32_t fx = (id.index - kNoteFxBase) / kNoteFxStride, k = (id.index - kNoteFxBase) % kNoteFxStride;
      if (fx >= c->noteFx.size()) return false;
      PluginState& ps = c->noteFx[fx];
      const PluginInfo* p = findPlugin(ps.type);
      if (!p || k >= p->params.size() || k >= ps.params.size()) return false;
      t.f = &ps.params[k];
      t.desc = p->params[k];
      return true;
    }
    if (id.index >= kChannelPluginBase) {
      const PluginInfo* p = findPlugin(c->plugin.type);
      size_t k = id.index - kChannelPluginBase;
      if (!p || k >= p->params.size() || k >= c->plugin.params.size()) return false;
      t.f = &c->plugin.params[k];
      t.desc = p->params[k];
      return true;
    }
    if (id.index >= kLayerMacroBase && id.index < kLayerMacroBase + static_cast<uint32_t>(kLayerMacros)) {  // K-169, K-245: every channel
      LayerMacro& m = c->macros[id.index - kLayerMacroBase];
      t.f = &m.value;
      t.desc = lin("", "%", 0, 1, 0);
      t.desc.name = m.name.empty() ? "Macro " + std::to_string(id.index - kLayerMacroBase + 1) : m.name;
      return true;
    }
    switch (static_cast<ChannelParam>(id.index)) {
      case ChannelParam::Volume: t.f = &c->gain; t.desc = lin("Volume", "%", 0.0, 1.25, 0.78); return true;
      case ChannelParam::Pan: t.f = &c->pan; t.desc = lin("Pan", "pan", -1.0, 1.0, 0.0); return true;
      case ChannelParam::Mute: t.b = &c->muted; t.desc = tog("Mute"); return true;
      case ChannelParam::Pitch: t.f = &c->pitchCents; t.desc = lin("Pitch", "ct", -kChannelPitchMaxCents, kChannelPitchMaxCents, 0); return true;
      case ChannelParam::Sustain: t.b = &c->sustainPedal; t.desc = tog("Sustain pedal"); return true;
      case ChannelParam::Transpose: t.i = &c->transpose; t.desc = lin("Transpose", "st", -kChannelTransposeMax, kChannelTransposeMax, 0); return true;
      default: return false;
    }
  }
  if (MixerTrack* m = s.mixerTrack(id.owner)) {
    if (id.index >= kSlotBase) {
      uint32_t slot = (id.index - kSlotBase) / kSlotStride, k = (id.index - kSlotBase) % kSlotStride;
      if (slot >= m->slots.size()) return false;
      EffectSlot& es = m->slots[slot];
      if (k == kSlotMix) {
        t.f = &es.mix;
        t.desc = lin("Mix", "%", 0, 1, 1);
        return true;
      }
      if (k == kSlotEnable) {
        t.b = &es.enabled;
        t.desc = tog("Effect on");
        return true;
      }
      const PluginInfo* p = findPlugin(es.plugin.type);
      if (!p || k >= p->params.size() || k >= es.plugin.params.size()) return false;
      t.f = &es.plugin.params[k];
      t.desc = p->params[k];
      return true;
    }
    if (id.index >= kLayerMacroBase && id.index < kLayerMacroBase + static_cast<uint32_t>(kLayerMacros)) {  // K-245: the track's macros
      LayerMacro& mc = m->macros[id.index - kLayerMacroBase];
      t.f = &mc.value;
      t.desc = lin("", "%", 0, 1, 0);
      t.desc.name = mc.name.empty() ? "Macro " + std::to_string(id.index - kLayerMacroBase + 1) : mc.name;
      return true;
    }
    if (id.index >= kSendBase && id.index < kSlotBase) {  // send level to a destination track
      size_t dest = id.index - kSendBase;
      if (dest >= s.mixer.size()) return false;
      for (auto& sd : m->sends)
        if (sd.to == s.mixer[dest].id && !sd.sidechain) {
          t.f = &sd.level;
          t.desc = lin("Send level", "%", 0.0, 1.25, 1.0);
          return true;
        }
      return false;
    }
    {
      const uint32_t ix = id.index, g0 = static_cast<uint32_t>(MixerParam::EqLowGain);
      if (ix >= g0 && ix < g0 + 9) {
        const uint32_t which = (ix - g0) / 3, band = (ix - g0) % 3;
        static const char* names[3][3] = {{"EQ low gain", "EQ mid gain", "EQ high gain"},
                                          {"EQ low freq", "EQ mid freq", "EQ high freq"},
                                          {"EQ low Q", "EQ mid Q", "EQ high Q"}};
        if (which == 0) t.f = &m->eqGain[band], t.desc = lin(names[0][band], "dB", -18.0, 18.0, 0.0);
        if (which == 1) {
          t.f = &m->eqFreq[band];
          t.desc = lin(names[1][band], "Hz", 20.0, 20000.0, kStripEqDefFreq[band]);
          t.desc.scale = ParamScale::Log;
        }
        if (which == 2) {
          t.f = &m->eqQ[band];
          t.desc = lin(names[2][band], "", 0.1, 10.0, kStripEqDefQ);
          t.desc.scale = ParamScale::Log;
        }
        return true;
      }
    }
    switch (static_cast<MixerParam>(id.index)) {
      case MixerParam::Volume: t.f = &m->volume; t.desc = lin("Volume", "%", 0.0, 1.25, 0.8); return true;
      case MixerParam::Pan: t.f = &m->pan; t.desc = lin("Pan", "pan", -1.0, 1.0, 0.0); return true;
      case MixerParam::StereoSep: t.f = &m->stereoSep; t.desc = lin("Stereo separation", "", -1.0, 1.0, 0.0); return true;
      case MixerParam::Mute: t.b = &m->muted; t.desc = tog("Mute"); return true;
      case MixerParam::Depth: t.f = &m->depth; t.desc = lin("Distance", "%", 0.0, 1.0, 0.0); return true;
      case MixerParam::Focus: t.f = &m->focus; t.desc = lin("Focus", "", -1.0, 1.0, 0.0); return true;
      // K-480 surround (the automation of Azimuth takes the shorter way round: core/Automation.cpp)
      case MixerParam::Azimuth: t.f = &m->az; t.desc = lin("Azimuth", "deg", -180.0, 180.0, 0.0); return true;
      case MixerParam::Spread: t.f = &m->spread; t.desc = lin("Spread", "%", 0.0, 1.0, surround::kSpreadStereo); return true;
      case MixerParam::SubSend: t.f = &m->sub; t.desc = lin("Sub send", "%", 0.0, 1.0, 0.0); return true;
      default: return false;
    }
  }
  if (SongLfo* l = s.lfo(id.owner)) {  // K-247: a board LFO's own settings
    switch (static_cast<lfo::LfoParam>(id.index)) {
      case lfo::LfoParam::Depth: t.f = &l->depth; t.desc = lin("Depth", "%", 0, 1, 1); return true;
      case lfo::LfoParam::Offset: t.f = &l->offset; t.desc = lin("Offset", "%", -1, 1, 0); return true;
      case lfo::LfoParam::Phase: t.f = &l->phase; t.desc = lin("Phase", "deg", 0, 360, 0); return true;
      case lfo::LfoParam::Smooth: t.f = &l->smoothMs; t.desc = lin("Smooth", "ms", 0, 500, 0); return true;
      case lfo::LfoParam::RateHz:
        t.f = &l->rateHz;
        t.desc = lin("Rate", "Hz", lfo::kMinHz, lfo::kMaxHz, 1);
        t.desc.scale = ParamScale::Log;
        return true;
      case lfo::LfoParam::RateNote: {
        t.i = &l->rateNote;
        t.desc = ParamDesc{"Rate (note)", "", 0, lfo::kRateCount - 1, lfo::kDefaultRateNote, ParamKind::Choice, ParamScale::Linear, {}};
        for (const char* n : lfo::kRateNames) t.desc.choices.push_back(n);
        return true;
      }
      case lfo::LfoParam::Character:  // 0.7.8: Chaos's calm..wild (a Chaos source's only)
        if (l->kind != LfoKind::Chaos) return false;
        t.f = &l->character;
        t.desc = lin("Character", "%", 0, 1, 0.5);
        return true;
      case lfo::LfoParam::Attack:  // K-476 M2: an Envelope's (fine control of short times)
      case lfo::LfoParam::Decay:
      case lfo::LfoParam::Release: {
        if (l->kind != LfoKind::Envelope) return false;
        const auto k = static_cast<lfo::LfoParam>(id.index);
        t.f = k == lfo::LfoParam::Attack ? &l->attackMs : k == lfo::LfoParam::Decay ? &l->decayMs : &l->releaseMs;
        t.desc = lin(k == lfo::LfoParam::Attack ? "Attack" : k == lfo::LfoParam::Decay ? "Decay" : "Release", "ms", 0, 10000,
                     k == lfo::LfoParam::Attack ? 5 : k == lfo::LfoParam::Decay ? 300 : 400);
        t.desc.scale = ParamScale::Curve501;  // (log-like from 0 ms)
        return true;
      }
      case lfo::LfoParam::Sustain:
        if (l->kind != LfoKind::Envelope) return false;
        t.f = &l->sustain;
        t.desc = lin("Sustain", "%", 0, 1, 0.6);
        return true;
      default: return false;
    }
  }
  return false;
}

}  // namespace

namespace {
std::atomic<ParamReadHook> readHook{nullptr};
}  // namespace

void setParamReadHook(ParamReadHook hook) { readHook.store(hook, std::memory_order_relaxed); }

std::optional<ParamDesc> describeParam(const Song& song, ParamId id) {
  if (ParamReadHook h = readHook.load(std::memory_order_relaxed)) h(id);
  Target t;
  if (!resolve(const_cast<Song&>(song), id, t)) return std::nullopt;
  return t.desc;
}

std::optional<double> getParam(const Song& song, ParamId id) {
  if (ParamReadHook h = readHook.load(std::memory_order_relaxed)) h(id);
  Target t;
  if (!resolve(const_cast<Song&>(song), id, t)) return std::nullopt;  // read-only use
  if (t.d) return *t.d;
  if (t.f) return *t.f;
  if (t.b) return *t.b ? 1.0 : 0.0;
  return static_cast<double>(*t.i);
}

bool setParam(Song& song, ParamId id, double value) {
  Target t;
  if (!resolve(song, id, t)) return false;
  double v = t.desc.clamp(value);
  if (t.d) *t.d = v;
  else if (t.f) *t.f = static_cast<float>(v);
  else if (t.b) *t.b = v >= 0.5;
  else *t.i = static_cast<int>(v < 0 ? v - 0.5 : v + 0.5);
  return true;
}

const char* midiCcRefusal(int cc) {
  if (cc == 64) return i18n::N_("CC 64 is the channel's Sustain pedal");
  if (cc < 1 || cc > 119) return i18n::N_("Choose a number from 1 to 119");
  if (cc >= 33 && cc <= 63) return i18n::N_("CC 33 to 63 only refine CC 1 to 31");
  if (cc == 6 || cc == 32 || (cc >= 96 && cc <= 101)) return i18n::N_("MIDI uses this number for settings of its own");
  return "";
}

bool channelCcAllowed(int cc) { return !*midiCcRefusal(cc); }

std::string midiCcName(int cc) {
  switch (cc) {
    case 1: return i18n::N_("Modulation (CC 1)");
    case 2: return i18n::N_("Breath (CC 2)");
    case 4: return i18n::N_("Foot pedal (CC 4)");
    case 5: return i18n::N_("Portamento time (CC 5)");
    case 7: return i18n::N_("MIDI volume (CC 7)");
    case 10: return i18n::N_("MIDI pan (CC 10)");
    case 11: return i18n::N_("Expression (CC 11)");
    case 66: return i18n::N_("Sostenuto (CC 66)");
    case 67: return i18n::N_("Soft pedal (CC 67)");
    case 71: return i18n::N_("Resonance (CC 71)");
    case 72: return i18n::N_("Release time (CC 72)");
    case 73: return i18n::N_("Attack time (CC 73)");
    case 74: return i18n::N_("Brightness (CC 74)");
    case 91: return i18n::N_("Reverb send (CC 91)");
    case 93: return i18n::N_("Chorus send (CC 93)");
    default: return "CC " + std::to_string(cc);
  }
}

ChannelCc* ensureChannelCc(Channel& c, int cc, float value) {
  if (!channelCcAllowed(cc)) return nullptr;
  auto it = std::lower_bound(c.midiCc.begin(), c.midiCc.end(), cc, [](const ChannelCc& x, int n) { return x.cc < n; });
  if (it != c.midiCc.end() && it->cc == cc) return &*it;
  if (value < 0) value = static_cast<float>(channelCcRest(cc));
  return &*c.midiCc.insert(it, ChannelCc{static_cast<uint8_t>(cc), std::min(value, 127.0f)});
}

bool channelCcUsed(const Song& song, ParamId id) {
  const Channel* c = song.channel(id.owner);
  if (!c) return false;
  auto on = [id](const auto& x) { return x.owner == id.owner && x.index == id.index; };
  auto any = [&](const auto& v) { return std::any_of(v.begin(), v.end(), on); };
  for (const ChannelAutoLane& l : c->automationLanes)
    if (l.index == id.index) return true;
  if (any(song.rackAutoLanes) || any(song.automations) || any(song.links) || any(song.modLinks)) return true;
  return std::any_of(song.patterns.begin(), song.patterns.end(), [&](const Pattern& p) { return any(p.automation); });
}

bool dropUnusedChannelCc(Song& song, ParamId id) {
  Channel* c = isChannelCc(id.index) ? song.channel(id.owner) : nullptr;
  if (!c || channelCcUsed(song, id)) return false;
  const int cc = static_cast<int>(id.index - kChannelCcBase);
  const auto it = std::find_if(c->midiCc.begin(), c->midiCc.end(), [cc](const ChannelCc& x) { return x.cc == cc; });
  if (it == c->midiCc.end()) return false;
  c->midiCc.erase(it);
  return true;
}

std::string paramDisplayName(const Song& song, ParamId id) {
  auto d = describeParam(song, id);
  if (!d) return "?";
  if (id.owner == kSongId && id.index >= kLayerMacroBase) return "Pads › " + d->name;  // K-100: the crossfader, a performance macro
  if (id.owner == kSongId) return d->name;
  if (const Channel* c = song.channel(id.owner)) {
    if (id.index >= kNoteFxBase && !isChannelCc(id.index)) {
      uint32_t fx = (id.index - kNoteFxBase) / kNoteFxStride;
      const PluginInfo* p = fx < c->noteFx.size() ? findPlugin(c->noteFx[fx].type) : nullptr;
      return c->name + " › " + (p ? p->name : std::string("Note effect")) + " › " + d->name;
    }
    return c->name + " › " + d->name;
  }
  int mi = song.mixerIndex(id.owner);
  if (mi >= 0) {
    std::string n = mixerTrackName(song, static_cast<size_t>(mi));
    if (id.index >= kSlotBase) {
      uint32_t slot = (id.index - kSlotBase) / kSlotStride;
      const PluginInfo* p = slot < song.mixer[static_cast<size_t>(mi)].slots.size() ? findPlugin(song.mixer[static_cast<size_t>(mi)].slots[slot].plugin.type) : nullptr;
      n += " › " + (p ? p->name : std::string("Slot ") + std::to_string(slot + 1));
    }
    // R09-07: a send's automation names its bus ("Keys › Send to Bus 1"), as the slot and the menu do.
    if (id.index >= kSendBase && id.index < kSlotBase && id.index - kSendBase < song.mixer.size())
      return n + " › Send to " + busName(song, id.index - kSendBase);
    return n + " › " + d->name;
  }
  if (song.lfo(id.owner)) return lfo::label(song, id.owner) + " › " + d->name;  // K-247
  return d->name;
}

std::string paramShownName(const Song& song, ParamId id) {
  const std::string n = paramDisplayName(song, id), sep = " \xE2\x80\xBA ";
  const size_t at = n.rfind(sep), from = at == std::string::npos ? 0 : at + sep.size();
  std::string own = i18n::trParam(n.substr(from));
  if (song.mixerIndex(id.owner) >= 0 && id.index >= kSendBase && id.index < kSlotBase && id.index - kSendBase < song.mixer.size()) {
    own = i18n::tr("Send to %s");  // (a send: its bus keeps its name)
    if (const size_t p = own.find("%s"); p != std::string::npos) own.replace(p, 2, busName(song, id.index - kSendBase));
  }
  return n.substr(0, from) + own;
}

namespace {
// K-245: a macro that drives something or has a name (core/Macros.h macro::assigned, kept here so
// this file needs nothing above it).
bool macroAssigned(const Song& song, ObjectId owner, int k) {
  const LayerMacro* m = nullptr;
  if (const Channel* c = song.channel(owner)) m = &c->macros[static_cast<size_t>(k)];
  else if (const MixerTrack* t = song.mixerTrack(owner)) m = &t->macros[static_cast<size_t>(k)];
  if (!m) return false;
  if (!m->name.empty()) return true;
  for (const auto& l : song.modLinks)
    if (l.sourceOwner == owner && l.sourceSlot == kLayerMacroSlot && l.sourceOutput == k) return true;
  return false;
}
}  // namespace

std::vector<ParamId> listParams(const Song& song) {
  std::vector<ParamId> out;
  for (uint32_t i = 0; i < static_cast<uint32_t>(SongParam::Count); ++i) out.push_back({kSongId, i});
  // K-100: the Pads view's crossfader (once there is a clip grid or a side set) and the performance
  // macros in use (driving something, named or moved).
  bool sides = false;
  for (const auto& t : song.tracks) sides = sides || t.xfade != 0;
  if (song.live.areaEnd > 0 || sides || song.perform.xfade != 0.5f) out.push_back({kSongId, 70});
  for (int k = 0; k < kPerfMacros; ++k) {
    const LayerMacro& m = song.perform.macros[static_cast<size_t>(k)];
    bool used = !m.name.empty() || m.value != 0;
    for (const auto& l : song.modLinks) used = used || (l.sourceOwner == kSongId && l.sourceSlot == kLayerMacroSlot && l.sourceOutput == k);
    if (used) out.push_back(layerMacroParam(kSongId, k));
  }
  for (const auto& c : song.channels) {
    for (uint32_t i = 0; i < static_cast<uint32_t>(ChannelParam::Count); ++i) out.push_back({c.id, i});
    for (const ChannelCc& x : c.midiCc) out.push_back(channelCcParam(c.id, x.cc));
    for (int k = 0; k < kLayerMacros; ++k)  // K-169: a layer's macros; K-245: another channel's assigned ones
      if (c.isLayer() || macroAssigned(song, c.id, k)) out.push_back(layerMacroParam(c.id, k));
    if (const PluginInfo* p = findPlugin(c.plugin.type))
      for (size_t k = 0; k < p->params.size(); ++k)
        if (!p->params[k].hidden) out.push_back(channelPluginParam(c.id, static_cast<int>(k)));
    for (size_t fx = 0; fx < c.noteFx.size(); ++fx)
      if (const PluginInfo* p = findPlugin(c.noteFx[fx].type))
        for (size_t k = 0; k < p->params.size(); ++k)
          if (!p->params[k].hidden) out.push_back(noteFxParam(c.id, static_cast<int>(fx), static_cast<int>(k)));
  }
  for (const auto& m : song.mixer) {
    // K-480: the surround parameters are offered on the inserts of a surround project only.
    const bool surr = song.surround.on() && m.id != song.masterId();
    for (uint32_t i = 0; i < static_cast<uint32_t>(surr ? MixerParam::Count : MixerParam::Azimuth); ++i) out.push_back({m.id, i});
    for (int k = 0; k < kLayerMacros; ++k)  // K-245: the track's assigned macros
      if (macroAssigned(song, m.id, k)) out.push_back(layerMacroParam(m.id, k));
    for (const auto& sd : m.sends)
      if (!sd.sidechain && song.mixerIndex(sd.to) >= 0) out.push_back(sendParam(m.id, song.mixerIndex(sd.to)));
    for (size_t s = 0; s < m.slots.size(); ++s) {
      const PluginInfo* p = findPlugin(m.slots[s].plugin.type);
      if (!p) continue;
      out.push_back(slotMixParam(m.id, static_cast<int>(s)));
      out.push_back(slotEnableParam(m.id, static_cast<int>(s)));
      for (size_t k = 0; k < p->params.size(); ++k)
        if (!p->params[k].hidden) out.push_back(slotParam(m.id, static_cast<int>(s), static_cast<int>(k)));
    }
  }
  for (const auto& l : song.lfos)  // K-247: the board's LFOs (0.7.8: Character is Chaos's alone)
    for (uint32_t i = 0; i < static_cast<uint32_t>(lfo::LfoParam::Count); ++i)
      if (lfo::isLfoParam(song, {l.id, i})) out.push_back({l.id, i});  // (K-476 M2: an envelope's settings)
  return out;
}

namespace {
std::string sourcePrefix(const Song& song, ObjectId owner, int slot, const PluginInfo** info) {
  *info = nullptr;
  if (slot < 0) {
    const Channel* c = song.channel(owner);
    if (!c) return "";
    *info = findPlugin(c->plugin.type);
    return c->name;
  }
  int mi = song.mixerIndex(owner);
  if (mi < 0) return "";
  const MixerTrack& m = song.mixer[static_cast<size_t>(mi)];
  if (static_cast<size_t>(slot) >= m.slots.size()) return "";
  *info = findPlugin(m.slots[static_cast<size_t>(slot)].plugin.type);
  return mixerTrackName(song, static_cast<size_t>(mi));
}
}  // namespace

std::vector<ControllerOutput> listControllerOutputs(const Song& song) {
  std::vector<ControllerOutput> out;
  auto add = [&](ObjectId owner, int slot) {
    const PluginInfo* info = nullptr;
    std::string prefix = sourcePrefix(song, owner, slot, &info);
    if (!info) return;
    for (size_t k = 0; k < info->outputs.size(); ++k)
      out.push_back({owner, slot, static_cast<int>(k), prefix + " › " + info->name + " › " + info->outputs[k]});
  };
  for (const auto& c : song.channels) add(c.id, -1);
  for (const auto& c : song.channels)  // K-169: layer macros
    if (c.isLayer())
      for (int k = 0; k < kLayerMacros; ++k) out.push_back({c.id, kLayerMacroSlot, k, controllerOutputName(song, c.id, kLayerMacroSlot, k)});
  for (const auto& m : song.mixer)
    for (size_t s = 0; s < m.slots.size(); ++s) add(m.id, static_cast<int>(s));
  return out;
}

bool internalLinkApplies(const Song& song, ParamId id) {
  if (id.owner == kNoId) return false;
  return describeParam(song, id).has_value();
}

std::string controllerOutputName(const Song& song, ObjectId owner, int slot, int output) {
  if (slot == kLayerMacroSlot) {  // K-169, K-245: a channel's or a mixer track's macro
    if (output < 0 || output >= kLayerMacros) return "?";
    const LayerMacro* m = nullptr;
    std::string owner_;
    if (owner == kSongId) m = &song.perform.macros[static_cast<size_t>(output)], owner_ = "Pads";  // K-100: a performance macro
    else if (const Channel* c = song.channel(owner)) m = &c->macros[static_cast<size_t>(output)], owner_ = c->name;
    else if (int mi = song.mixerIndex(owner); mi >= 0)
      m = &song.mixer[static_cast<size_t>(mi)].macros[static_cast<size_t>(output)], owner_ = mixerTrackName(song, static_cast<size_t>(mi));
    if (!m) return "?";
    return owner_ + " › " + (m->name.empty() ? "Macro " + std::to_string(output + 1) : m->name);
  }
  const PluginInfo* info = nullptr;
  std::string prefix = sourcePrefix(song, owner, slot, &info);
  if (!info || output < 0 || static_cast<size_t>(output) >= info->outputs.size()) return "?";
  return prefix + " › " + info->name + " › " + info->outputs[static_cast<size_t>(output)];
}

bool isModulated(const Song& song, ParamId id) {
  const ModLink* l = findModLink(song, id.owner, id.index);
  return l && l->enabled && isControllerSource(song, l->sourceOwner, l->sourceSlot);
}

bool showsLiveValue(const Song& song, ParamId id, bool live, bool playing, bool editing) {
  return live && !editing && (playing || isModulated(song, id));
}

}  // namespace gl
