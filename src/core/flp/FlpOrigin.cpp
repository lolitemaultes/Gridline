// Gridline — FL origin capture and object fingerprints (see FlpOrigin.h).
#include "FlpOrigin.h"
#include <cmath>
#include <cstring>
#include "../Arrangements.h"
#include "../TrackIconSet.h"
#include "Flp.h"
#include "FlpWrapper.h"

namespace gl::flp {

std::string originKey(const char* kind, ObjectId id) { return std::string(kind) + "/" + std::to_string(id); }
std::string pluginKey(ObjectId owner, int slot) { return "plug/" + std::to_string(owner) + "/" + std::to_string(slot); }

int IndexMap::owner(ObjectId id) const {
  if (id == kSongId) return -2;
  if (int c = ch(id); c >= 0) return c;
  if (int i = ins(id); i >= 0) return 0x10000 + i;
  return -1;
}

namespace {

// FNV-1a over a canonical byte stream of typed values.
struct Fp {
  uint64_t h = 1469598103934665603ull;
  void bytes(const void* p, size_t n) {
    const auto* c = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ c[i]) * 1099511628211ull;
  }
  Fp& i(int64_t v) {
    bytes(&v, sizeof v);
    return *this;
  }
  Fp& f(double v) {
    bytes(&v, sizeof v);
    return *this;
  }
  Fp& s(const std::string& v) {
    i(static_cast<int64_t>(v.size()));
    bytes(v.data(), v.size());
    return *this;
  }
  Fp& tag(const char* t) { return s(t); }
  Fp& plugin(const PluginState& p) {
    s(p.type).i(static_cast<int64_t>(p.params.size()));
    for (float x : p.params) f(x);
    s(p.data);
    if (!p.ins.empty()) s(p.ins);  // J-72: channel envelopes (state copies, channel events 218 / 219)
    return *this;
  }
  Fp& point(const AutoPoint& p) { return i(p.pos).f(p.value).f(p.tension).i(static_cast<int>(p.shape)); }
};

}  // namespace

uint64_t fingerprintPlugin(const PluginState& p) {
  Fp h;
  h.tag("plugin").plugin(p);
  return h.h;
}

uint64_t fingerprintChannel(const Channel& c, const IndexMap& m) {
  Fp h;
  h.tag("channel").s(c.name).i(c.color).f(c.gain).f(c.pan).i(c.muted);
  // The pitch: whole semitones hash as they did before the knob held cents (older fingerprints match).
  if (std::fmod(static_cast<double>(c.pitchCents), 100.0) == 0.0) {
    h.i(static_cast<int>(c.pitchCents / 100.0f));
  } else {
    h.f(c.pitchCents);
  }
  h.i(m.ins(c.mixerTrack));
  h.i(trackicon::exportFl(c.icon, c.flIcon));  // J-39, J-211: the FL number it exports as (older fingerprints hashed flIcon)
  // A plugin channel's instrument has its own origin entry; a sampler's
  // settings are channel events.
  if (c.plugin.type == "gl.sampler" || c.plugin.type.empty()) h.plugin(c.plugin);
  else h.s(c.plugin.type);
  if (!c.plugin.ins.empty() && c.plugin.type != "gl.sampler") h.s(c.plugin.ins);  // J-72: written as events 218 / 219
  h.i(static_cast<int64_t>(c.noteFx.size()));
  for (const auto& n : c.noteFx) h.plugin(n);
  if (c.noteFxOff) h.s("off").i(static_cast<int64_t>(c.noteFxOff));  // K-630 (only when set: older fingerprints stay)
  h.i(c.fine).f(c.swingMix).f(c.timeShift).i(c.polyphony).i(c.mono).i(c.porta).f(c.portaTime).i(c.cutGroup).i(c.cutBy);
  h.i(c.echo.count).f(c.echo.feedback).f(c.echo.time).f(c.echo.pan).i(c.echo.pitch).i(c.echo.pingPong).f(c.echo.modX).f(c.echo.modY);
  h.i(static_cast<int64_t>(c.layer.size()));
  for (ObjectId k : c.layer) h.i(m.ch(k));
  h.i(c.layerMode).i(c.group);
  h.i(static_cast<int64_t>(c.auxOuts.size()));
  for (ObjectId k : c.auxOuts) h.i(m.ins(k));
  h.i(c.midiOutPort).i(c.midiInPort);
  return h.h;
}

uint64_t fingerprintPattern(const Pattern& p, const Song& s, const IndexMap& m) {
  Fp h;
  h.tag("pattern").s(p.name).i(p.color).i(p.stepsPerBar).i(p.bars).i(s.barTicks());
  if (p.ownMeter()) h.tag("meter").i(p.meterNum).i(p.meterDen);  // K-179 (only then: stored fingerprints stay valid)
  for (const auto& [ch, v] : p.steps) {
    h.i(m.ch(ch)).i(static_cast<int64_t>(v.size()));
    for (uint8_t x : v) h.i(x);
  }
  for (const auto& [ch, v] : p.notes) {
    h.i(m.ch(ch)).i(static_cast<int64_t>(v.size()));
    for (const Note& n : v) {
      h.i(n.start).i(n.length).i(n.pitch).i(n.velocity).i(n.pan).i(n.fine).i(n.release).i(n.modX).i(n.modY).i(n.color).i(n.slide).i(n.porta).i(n.muted);
      if (n.step) h.tag("step");  // K-22: written as a step note (only then: stored fingerprints stay valid)
      if (!n.bend.empty()) {  // K-28: a bend drawn on an imported note changes what export writes (only then: stored fingerprints stay valid)
        h.tag("bend");
        for (const auto& b : n.bend) h.f(b.tick).f(b.semis).i(b.curve).f(b.tension);
      }
    }
  }
  for (const auto& l : p.automation) {
    h.i(m.owner(l.owner)).i(l.index).i(static_cast<int64_t>(l.points.size()));
    for (const auto& pt : l.points) h.point(pt);
    // J-173: what a pattern automation clip changes in the events (only when not a plain lane's,
    // so fingerprints stored before stay valid)
    if (l.min != 0.0f || l.max != 1.0f || l.loop > 0) h.tag("clip").f(l.min).f(l.max).i(l.loop);
  }
  for (const auto& [ch, v] : p.stepProps) {
    h.i(m.ch(ch)).i(static_cast<int64_t>(v.size()));
    for (const auto& sp : v) h.i(sp.pitch).i(sp.pan).i(sp.release).i(sp.fine).i(sp.modX).i(sp.modY).i(sp.shift);
  }
  if (p.loop) h.tag("loop");  // Q-1 (only when on: fingerprints of FL's usual patterns stay as they were)
  return h.h;
}

uint64_t fingerprintInsert(const MixerTrack& t, const IndexMap& m) {
  Fp h;
  h.tag("insert").s(t.name).i(t.color).f(t.volume).f(t.pan).f(t.stereoSep).i(t.muted).i(t.solo).i(t.invertPolarity).i(t.swapLR);
  for (const auto& sl : t.slots) h.i(sl.enabled).f(sl.mix).i(sl.plugin.empty());
  for (const auto& sd : t.sends) h.i(m.ins(sd.to)).f(sd.level).i(sd.sidechain).i(sd.preFader);
  for (int b = 0; b < 3; ++b) h.f(t.eqGain[static_cast<size_t>(b)]).f(t.eqFreq[static_cast<size_t>(b)]).f(t.eqQ[static_cast<size_t>(b)]);
  h.i(0).i(t.disabled).i(t.dock).i(t.latencyOffset).i(t.threaded).s(t.group).i(t.input).i(t.inputStereo).i(t.monitor).i(t.armed);
  h.i(t.separator).i(t.locked).i(trackicon::exportFl(t.icon, t.flIcon));  // J-39; J-211: the icon counts by its FL number (the 0 above was the icon, kept so older fingerprints hold)
  return h.h;
}

uint64_t fingerprintAutomation(const AutomationClip& a, const IndexMap& m) {
  Fp h;
  h.tag("automation").s(a.name).i(a.color).i(m.owner(a.owner)).i(a.index).f(a.min).f(a.max).i(a.loop);
  for (const auto& p : a.points) h.point(p);
  return h.h;
}

uint64_t fingerprintClip(const Clip& c, const IndexMap& m) {
  Fp h;
  h.tag("clip").i(static_cast<int>(c.kind)).i(m.pat(c.pattern)).i(c.track).i(c.start).i(c.length);
  h.i(c.kind == ClipKind::Audio ? m.ch(c.source) : c.kind == ClipKind::Automation ? m.aut(c.source) : -1);
  h.i(c.offset).i(c.muted).f(c.audioStart).f(c.audioEnd).f(c.fadeIn).f(c.fadeOut).f(c.gain).f(c.pitch).f(c.stretch).f(c.syncBpm).i(c.reverse);
  h.i(c.group != kNoId).i(c.launched);  // J-39 (the group number is solved at export)
  h.i(c.fadeInShape).i(c.fadeOutShape).f(c.fadeInTension).f(c.fadeOutTension).i(c.fadeInManual).i(c.fadeOutManual);  // J-43
  if (c.tempoLock) h.tag("tempoLock");  // J-193 (only when set: imported clips keep their fingerprint)
  if (c.rateFit != 1.0) h.tag("rateFit").f(c.rateFit);
  if (!c.warp.empty()) {  // K-85 (only when set: imported clips keep their fingerprint)
    h.tag("warp");
    for (const WarpMarker& m : c.warp) h.f(m.at).f(m.to);
  }
  return h.h;
}

uint64_t fingerprintArrangement(const std::vector<PlaylistTrack>& tracks, const std::vector<Marker>& markers, const LiveSettings& live,
                                const std::string& name) {
  Fp h;
  h.tag("arrangement").s(name).i(live.areaEnd).i(static_cast<int64_t>(tracks.size()));
  for (const auto& t : tracks)
    h.s(t.name).i(t.color).i(t.muted).f(t.height).i(static_cast<int>(t.launch)).i(static_cast<int>(t.pad)).i(static_cast<int>(t.follow))
        .i(static_cast<int>(t.syncStart)).i(t.groupSize).i(t.folded).i(t.locked).i(trackicon::exportFl(t.icon, t.flIcon));
  for (const auto& mk : markers) h.i(mk.pos).s(mk.name).i(mk.timeSigNum).i(mk.timeSigDen).i(static_cast<int>(mk.action));
  return h.h;
}

uint64_t fingerprintProject(const Song& s) {
  Fp h;
  h.tag("project").i(s.ppq).f(s.tempo).i(s.timeSigNum).i(s.timeSigDen).f(s.swing).f(s.masterPitch);
  h.i(s.autoCrossfades);  // J-43
  if (!s.groove.isDefault()) {  // K-151 (a project without a swing preset keeps its old fingerprint)
    h.tag("groove").i(s.groove.shape.grid).i(s.groove.shape.cycle).f(s.groove.accent).s(s.groove.preset);
    for (float t : s.groove.shape.timing) h.f(t);
    for (float v : s.groove.shape.velocity) h.f(v);
  }
  h.s(s.info.title).s(s.info.author).s(s.info.genre).s(s.info.url).s(s.info.comments).i(s.info.created).i(s.info.workTime);
  for (const auto& g : s.channelGroups) h.s(g);
  return h.h;
}

uint64_t fingerprintLinks(const Song& s, const IndexMap& m) {
  Fp h;
  h.tag("links");
  for (const auto& l : s.links)
    h.i(l.cc).i(l.midiChannel).i(m.owner(l.owner)).i(l.index).f(l.min).f(l.max).i(static_cast<int>(l.source)).i(l.port).i(static_cast<int>(l.curve))
        .s(l.formula).i(l.invert).i(static_cast<int>(l.takeover)).i(static_cast<int>(l.encoder)).f(l.sensitivity).i(static_cast<int>(l.button))
        .i(static_cast<int>(l.action));
  for (const auto& l : s.links)  // 0.7.9 (only links with their own curve settings: older fingerprints stay)
    if (!l.curveShape.isDefault()) h.tag("curve").i(l.curveShape.steps).f(l.curveShape.bend).i(static_cast<int>(l.curveShape.points.size()));
  return h.h;
}

uint64_t fingerprintModLinks(const Song& s, const IndexMap& m) {
  Fp h;
  h.tag("modlinks");
  for (const auto& l : s.modLinks)
    h.i(m.owner(l.sourceOwner)).i(l.sourceSlot).i(l.sourceOutput).i(m.owner(l.owner)).i(l.index).f(l.min).f(l.max).i(static_cast<int>(l.curve))
        .s(l.formula).f(l.smoothMs).i(l.enabled);
  for (const auto& l : s.modLinks)  // 0.7.9 (as above)
    if (!l.curveShape.isDefault()) h.tag("curve").i(l.curveShape.steps).f(l.curveShape.bend).i(static_cast<int>(l.curveShape.points.size()));
  for (const auto& l : s.modLinks)  // K-476: round the knob, turned over (as above: an imported link has neither, so older fingerprints stay)
    if (l.mode != kModAbsolute || l.invert) h.tag("how").i(m.owner(l.owner)).i(l.index).i(l.mode).f(l.amount).i(l.direction).i(l.invert);
  return h.h;
}

EventList originEvents(const Song& s, const std::string& key) {
  auto it = s.flOrigin.blobs.find(key);
  return it == s.flOrigin.blobs.end() ? EventList{} : decodeEvents(it->second);
}

int originIndex(const EventList& ev) {
  const RawEvent* e = findRaw(ev, kFlIndex);
  return e && e->data.size() >= 4 ? static_cast<int>(e->value()) : -1;
}

bool originFingerprint(const EventList& ev, uint64_t& out) {
  const RawEvent* e = findRaw(ev, kFingerprint);
  if (!e || e->data.size() != 8) return false;
  out = 0;
  for (int i = 0; i < 8; ++i) out |= static_cast<uint64_t>(e->data[static_cast<size_t>(i)]) << (8 * i);
  return true;
}

std::string originGlType(const EventList& ev) {
  const RawEvent* e = findRaw(ev, kGlType);
  return e ? std::string(e->data.begin(), e->data.end()) : std::string();
}

bool originTypeMatches(const EventList& ev, const std::string& type) {
  const std::string t = originGlType(ev);
  if (t == type) return true;
  // J-171: a plugin in FL's wrapper that was not installed at import (a
  // stand-in was recorded, e.g. Plasma for Serum 2) and is exported as the
  // plugin itself again: the wrapper's own identity is that plugin.
  if (type.rfind("vst2:", 0) == 0 || type.rfind("vst3:", 0) == 0 || type.rfind("au:", 0) == 0) {
    const RawEvent* n = findRaw(ev, 201);
    const RawEvent* st = findRaw(ev, 213);
    std::string name;
    for (size_t i = 0; n && i + 1 < n->data.size() && (n->data[i] || n->data[i + 1]); i += 2) name += static_cast<char>(n->data[i]);
    WrapperInfo w;
    if (name == "Fruity Wrapper" && st && parseWrapper(st->data.data(), st->data.size(), w) && w.savedType() == type) return true;
  }
  // J-53: FLEX channels imported before the stand-ins were recorded as the
  // instrument that approximated them (Analog / Keys / FM); they load as
  // "gl.flex" now and keep their origin.
  if (type == "gl.flex" && (t == "gl.analog" || t == "gl.keys" || t == "gl.fm"))
    if (const RawEvent* n = findRaw(ev, 201)) {
      std::string name;
      for (size_t i = 0; i + 1 < n->data.size() && (n->data[i] || n->data[i + 1]); i += 2) name += static_cast<char>(n->data[i]);
      return name == "FLEX";
    }
  return false;
}

EventList stripPseudo(const EventList& ev) {
  EventList out;
  out.reserve(ev.size());
  for (const auto& e : ev)
    if (e.id != kFlIndex && e.id != kFingerprint && e.id != kGlType) out.push_back(e);
  return out;
}

namespace {

RawEvent pseudoIndex(int idx) {
  RawEvent e;
  e.id = kFlIndex;
  ByteWriter w;
  w.u32(static_cast<uint32_t>(idx));
  e.data = w.b;
  return e;
}
RawEvent pseudoFp(uint64_t v) {
  RawEvent e;
  e.id = kFingerprint;
  ByteWriter w;
  w.u64(v);
  e.data = w.b;
  return e;
}
RawEvent pseudoType(const std::string& t) {
  RawEvent e;
  e.id = kGlType;
  e.data.assign(t.begin(), t.end());
  return e;
}

// Section events without the link events the splitter files under whatever
// section is open (226 / 227 are written between the pattern and channel runs).
EventList sectionEvents(const std::vector<Event>& evs) {
  EventList out;
  for (const Event& e : evs)
    if (e.id != 226 && e.id != 227) {
      RawEvent r;
      r.id = e.id;
      r.data.assign(e.data, e.data + e.size);
      out.push_back(std::move(r));
    }
  return out;
}

EventList pluginEvents(const std::vector<Event>& evs) {
  EventList out;
  for (const Event& e : evs)
    if (e.id == 201 || e.id == 212 || e.id == 213) {
      RawEvent r;
      r.id = e.id;
      r.data.assign(e.data, e.data + e.size);
      out.push_back(std::move(r));
    }
  return out;
}

}  // namespace

void captureOrigin(Context& c) {
  Song& s = c.song;
  auto put = [&](const std::string& key, EventList ev) { s.flOrigin.blobs[key] = eventsBlob(ev); };
  IndexMap m;
  for (const auto& [fl, id] : c.channelIds) m.channel[id] = fl;
  for (const auto& [fl, id] : c.automationIds) m.automation[id] = fl;
  for (const auto& [fl, id] : c.patternIds) m.pattern[id] = fl;
  for (const auto& [fl, id] : c.insertIds) m.insert[id] = fl;

  {
    EventList ev = toRaw(c.sec.project);
    ev.push_back(pseudoFp(fingerprintProject(s)));
    put("proj", std::move(ev));
  }
  {
    EventList links, mods;
    for (const Event& e : c.file.events) {
      if (e.id == 226) links.push_back({e.id, Bytes(e.data, e.data + e.size)});
      if (e.id == 227 && e.size >= 2 && (e.u16(0) & 0x8000)) mods.push_back({e.id, Bytes(e.data, e.data + e.size)});
    }
    links.push_back(pseudoFp(fingerprintLinks(s, m)));
    mods.push_back(pseudoFp(fingerprintModLinks(s, m)));
    put("links", std::move(links));
    put("modlinks", std::move(mods));
  }
  // Channels, automation channels and their plugins.
  for (const auto& [fl, evs] : c.sec.channels) {
    if (auto a = c.automationIds.find(fl); a != c.automationIds.end()) {
      EventList ev = sectionEvents(evs);
      for (const Event& e : c.file.events)  // its target links
        if (e.id == 227 && e.size >= 4 && !(e.u16(0) & 0x8000) && e.u16(2) == fl) ev.push_back({e.id, Bytes(e.data, e.data + e.size)});
      ev.push_back(pseudoIndex(fl));
      if (const AutomationClip* ac = s.automation(a->second)) ev.push_back(pseudoFp(fingerprintAutomation(*ac, m)));
      put(originKey("auto", a->second), std::move(ev));
      continue;
    }
    auto id = c.channelIds.find(fl);
    if (id == c.channelIds.end()) continue;
    const Channel* ch = s.channel(id->second);
    if (!ch) continue;
    EventList ev = sectionEvents(evs);
    ev.push_back(pseudoIndex(fl));
    ev.push_back(pseudoFp(fingerprintChannel(*ch, m)));
    put(originKey("ch", ch->id), std::move(ev));
    if (c.channelPlugins.count(fl)) {
      EventList pe = pluginEvents(evs);
      pe.push_back(pseudoType(ch->plugin.type));
      pe.push_back(pseudoFp(fingerprintPlugin(ch->plugin)));
      put(pluginKey(ch->id, -1), std::move(pe));
    }
  }
  // Patterns (also the ones created for placed-but-unsaved FL patterns).
  for (const auto& [fl, id] : c.patternIds) {
    const Pattern* p = s.pattern(id);
    if (!p) continue;
    EventList ev;
    if (auto it = c.sec.patterns.find(fl); it != c.sec.patterns.end()) ev = sectionEvents(it->second);
    ev.push_back(pseudoIndex(fl));
    ev.push_back(pseudoFp(fingerprintPattern(*p, s, m)));
    put(originKey("pat", id), std::move(ev));
  }
  // Arrangements and their clips.
  for (const auto& [fl, evs] : c.sec.arrangements) {
    auto gi = c.arrangementIndex.find(fl);
    if (gi == c.arrangementIndex.end()) continue;
    EventList ev;
    for (const Event& e : evs)
      if (e.id != 233 && e.id != 226 && e.id != 227) ev.push_back({e.id, Bytes(e.data, e.data + e.size)});
    ev.push_back(pseudoIndex(fl));
    const bool current = s.arrangements.empty() || gi->second == s.currentArrangement;
    const Arrangement* a = s.arrangements.empty() ? nullptr : &s.arrangements[static_cast<size_t>(gi->second)];
    const std::string name = a ? a->name : "Arrangement";
    ev.push_back(pseudoFp(current ? fingerprintArrangement(s.tracks, s.markers, s.live, name)
                                  : fingerprintArrangement(a->tracks, a->markers, a->live, name)));
    put("arr/" + std::to_string(gi->second), std::move(ev));
  }
  forEachArrangementClip(s, [&](const Clip& cl) {
    auto r = c.clipRecords.find(cl.id);
    if (r == c.clipRecords.end()) return;
    EventList ev;
    ev.push_back({233, Bytes(r->second.begin(), r->second.end())});
    ev.push_back(pseudoFp(fingerprintClip(cl, m)));
    put(originKey("clip", cl.id), std::move(ev));
  });
  // Mixer: insert events + their 225 records, slot plugins.
  std::map<int, EventList> recs;  // FL insert → its 225 records (one event each)
  EventList loose;
  {
    int base = -1;
    for (const Event& e : c.sec.mixerParams)
      for (uint32_t i = 0; i + 12 <= e.size; i += 12) {
        const int kind = e.u8(i + 5);
        if (kind == 31 || kind == 32) base = base < 0 ? (e.u16(i + 6) >> 6) : std::min(base, e.u16(i + 6) >> 6);
      }
    for (const Event& e : c.sec.mixerParams)
      for (uint32_t i = 0; i + 12 <= e.size; i += 12) {
        const int kind = e.u8(i + 5);
        const int ins = base >= 0 ? (e.u16(i + 6) >> 6) - base : -1;
        RawEvent r{225, Bytes(e.data + i, e.data + i + 12)};
        if ((kind == 31 || kind == 32) && ins >= 0) recs[ins].push_back(std::move(r));
        else loose.push_back(std::move(r));
      }
    if (base >= 0) loose.push_back(pseudoIndex(base));  // the base the records were written with
  }
  put("mxp", std::move(loose));
  for (const auto& [fl, id] : c.insertIds) {
    const MixerTrack* t = s.mixerTrack(id);
    if (!t || fl < 0 || static_cast<size_t>(fl) >= c.sec.inserts.size()) continue;
    const auto& in = c.sec.inserts[static_cast<size_t>(fl)];
    EventList ev = toRaw(in.events);
    for (auto& r : recs[fl]) ev.push_back(std::move(r));
    ev.push_back(pseudoIndex(fl));
    ev.push_back(pseudoFp(fingerprintInsert(*t, m)));
    put(originKey("mx", id), std::move(ev));
    size_t movedNext = 0;  // J-205: instruments moved out of this insert's slots, in slot order
    for (size_t k = 0; k < in.slots.size() && k < t->slots.size(); ++k) {
      if (in.slots[k].events.empty()) continue;
      EventList pe = toRaw(in.slots[k].events);
      const PluginState* psp = &t->slots[k].plugin;
      if (psp->empty()) {
        // A slot plugin the import made a channel of (importPlugins): the
        // channel routed here, not an FL channel; the exporter writes it back
        // into this slot ("slotch/<channel>" = "<insert id>/<slot>").
        bool scratcher = false;
        for (const RawEvent& e : pe)
          if (e.id == 201) scratcher = scratcher || e.view().text() == "Fruity Scratcher";
        size_t n = 0;
        for (const Channel& ch : s.channels) {
          if (!scratcher || m.channel.count(ch.id) || ch.mixerTrack != id || ch.plugin.type != "gl.turntable") continue;
          if (n++ != movedNext) continue;
          ++movedNext;
          s.flOrigin.blobs[originKey("slotch", ch.id)] = std::to_string(id) + "/" + std::to_string(k);
          psp = &ch.plugin;
          break;
        }
      }
      const PluginState& ps = *psp;
      pe.push_back(pseudoType(ps.type));
      pe.push_back(pseudoFp(fingerprintPlugin(ps)));
      put(pluginKey(id, static_cast<int>(k)), std::move(pe));
    }
  }
  // Inserts the importer trimmed (unused): their events as they were, by FL index.
  for (size_t fl = 0; fl + 1 < c.sec.inserts.size(); ++fl) {
    if (c.insertIds.count(static_cast<int>(fl))) continue;
    EventList ev = toRaw(c.sec.inserts[fl].events);
    for (auto& r : recs[static_cast<int>(fl)]) ev.push_back(std::move(r));
    ev.push_back(pseudoIndex(static_cast<int>(fl)));
    put("mxfl/" + std::to_string(fl), std::move(ev));
  }
  if (c.sec.inserts.size() > c.insertIds.size() && !c.sec.inserts.empty()) {
    EventList ev = toRaw(c.sec.inserts.back().events);
    ev.push_back(pseudoIndex(static_cast<int>(c.sec.inserts.size()) - 1));
    put("mxcur", std::move(ev));
  }
}

}  // namespace gl::flp
