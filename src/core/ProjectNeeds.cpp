// Gridline - 0.8.0: which songs need project format 11 (see ProjectNeeds.h).
#include "ProjectNeeds.h"
#include <algorithm>
#include <iterator>
#include "../packs/modulation/junction.h"
#include "../packs/modulation/modulation.h"
#include "EffectSlots.h"
#include "FlexStandin.h"
#include "Json.h"
#include "Params.h"
#include "PluginInfo.h"
#include "SurroundOps.h"

namespace gl {
namespace {

namespace md = packs::modulation;

// How many parameters 0.7.9 knew of the plugins that have got more since. It cuts the rest off.
struct Known {
  const char* type;
  size_t params;
};
constexpr Known kKnown079[] = {{"gl.arp", 10},      {"gl.autox", 62},      {"gl.dcosynth", 174}, {"gl.fmduo", 22},    {"gl.keymap", 18},   {"gl.patchplayer", 30},
                               {"gl.plasma", 2216}, {"gl.plucker", 5},     {"gl.pocketsynth", 43}, {"gl.scribe", 5}, {"gl.sweepkick", 8}, {"gl.timegate", 41}};

// The parameters 0.7.9 cuts off change something: without them the plugin loads here with other values.
bool newParams(const PluginState& p) {
  for (const Known& k : kKnown079) {
    if (p.type != k.type) continue;
    if (p.params.size() <= k.params) return false;
    PluginState cut;
    cut.type = p.type;
    cut.params.assign(p.params.begin(), p.params.begin() + static_cast<std::ptrdiff_t>(k.params));
    normalizePluginState(cut);
    for (size_t i = k.params; i < p.params.size() && i < cut.params.size(); ++i)
      if (p.params[i] != cut.params[i]) return true;
    return false;
  }
  return false;
}

// Plasma's frequency shifter with the clean pair of filters (its data marks the slot; 0.7.9 plays the older pair).
bool newShifter(const PluginState& p) {
  if (p.data.find("\"fxExtra\"") == std::string::npos) return false;
  Json j;
  const Json* fx = jsonParse(p.data, j) ? j.find("fxExtra") : nullptr;
  if (!fx || !fx->is(Json::Type::Object)) return false;
  return std::any_of(fx->object.begin(), fx->object.end(), [](const auto& e) { return e.second.is(Json::Type::Object) && e.second.num("v", 0) >= 2; });
}

// A Scribe take (the model as text, or a clip's record with the model inside) as only 0.8.0 plays it: found by the newer
// analysis (3), made of chords, rendered by a newer renderer, or in the song's key.
bool newTake(const std::string& text) {
  Json j;
  if (text.empty() || !jsonParse(text, j)) return false;
  const Json* m = j.find("model");
  if (!m) m = &j;
  if (const Json* a = m->find("ana"); a && a->is(Json::Type::Object))
    if (a->num("ver", 0) > 2 || a->num("renderer", 1) > 1 || a->text("mode") == "polyphonic") return true;
  const Json* g = m->find("g");
  return g && g->is(Json::Type::Object) && g->num("fromSong", 0) != 0;
}

bool newPlugin(const PluginState& p) {
  if (p.empty()) return false;
  if (p.type == "gl.furrow") return true;
  if (p.type == "gl.chord") return !p.params.empty() && p.params[0] > static_cast<float>(md::kChLaneChord) - 0.5f;
  if (p.type == "gl.plasma" && newShifter(p)) return true;
  // DCO Synth's level: the classic engine (parameter 173 at 0) plays the same in both.
  if (p.type == "gl.dcosynth" && p.params.size() > 173 && p.params[173] < 0.5f) return false;
  // Twin String's low cut that stops at half the note: only the waveguide engine has it; 0.7.9 knew 115 parameters.
  if (p.type == "gl.twinstring") return p.params.size() > 115 && p.params[114] < 0.5f && p.params[115] < 0.5f;
  // Preset Stand-in plays the delay's Mod and Tone and the reverb's Mod now: 0.7.9 kept them and did not play them.
  if (p.type == flex::kType) return p.params.size() > flex::PPlainFx && p.params[flex::PPlainFx] < 0.5f && flex::plainFxMatters(p);
  if (p.type == "gl.scribe" && newTake(p.model)) return true;
  if ((p.type == "gl.patcher" || p.type == "gl.patcherfx") && !p.data.empty()) {  // (Junction hosts no Junction)
    const md::JGraph g = md::junctionOf(p);
    return std::any_of(g.nodes.begin(), g.nodes.end(), [](const md::JNode& n) { return newPlugin(n.plugin); });
  }
  return newParams(p);
}

// Automation or a link moves a parameter 0.7.9 cuts off.
bool beyond079(const PluginState& p, uint32_t param) {
  return std::any_of(std::begin(kKnown079), std::end(kKnown079), [&](const Known& k) { return p.type == k.type && param >= k.params; });
}
bool newTarget(const Song& s, ObjectId owner, uint32_t index) {
  if (const Channel* c = s.channel(owner)) {
    if (index >= kNoteFxBase) {
      const size_t fx = (index - kNoteFxBase) / kNoteFxStride;
      return fx < c->noteFx.size() && beyond079(c->noteFx[fx], (index - kNoteFxBase) % kNoteFxStride);
    }
    return index >= kChannelPluginBase && beyond079(c->plugin, index - kChannelPluginBase);
  }
  const MixerTrack* m = index >= kSlotBase ? s.mixerTrack(owner) : nullptr;
  if (!m) return false;
  const size_t slot = (index - kSlotBase) / kSlotStride;
  const uint32_t param = (index - kSlotBase) % kSlotStride;
  return slot < m->slots.size() && param < kSlotMix && beyond079(m->slots[slot].plugin, param);
}

template <class V, class F>
bool any(const V& v, F f) {
  return std::any_of(std::begin(v), std::end(v), f);
}

// ---- one predicate per row of the table below
bool usesNewPlugin(const Song& s) {
  return any(s.channels, [](const Channel& c) { return newPlugin(c.plugin) || any(c.noteFx, newPlugin); }) ||
         any(s.mixer, [](const MixerTrack& m) { return any(m.slots, [](const EffectSlot& e) { return newPlugin(e.plugin); }); });
}
bool movesNewControl(const Song& s) {
  const auto moves = [&s](const auto& t) { return newTarget(s, t.owner, t.index); };
  return any(s.modLinks, moves) || any(s.automations, moves) || any(s.patterns, [&](const Pattern& p) { return any(p.automation, moves); });
}
bool usesSurround(const Song& s) {
  return !s.surround.isDefault() ||
         any(s.mixer, [](const MixerTrack& m) { return m.placed || m.az != 0.0f || m.spread != surround::kSpreadStereo || m.sub != 0.0f || m.sbus; });
}
bool usesNoteEnvelope(const Song& s) {
  return any(s.lfos, [](const SongLfo& l) { return l.kind == LfoKind::Envelope; });
}
// 0.7.9 plays the clip grid as the start of the song.
bool usesGridOnly(const Song& s) {
  return (s.live.gridOnly && s.live.areaEnd > 0) || any(s.arrangements, [](const Arrangement& a) { return a.live.gridOnly && a.live.areaEnd > 0; });
}
bool usesNewTake(const Song& s) {
  const auto in = [](const Clip& c) { return newTake(c.scribe); };
  return any(s.playlist, in) || any(s.arrangements, [&](const Arrangement& a) { return any(a.playlist, in); });
}
bool usesCompVersions(const Song& s) { return !s.takeComps.empty(); }
bool usesWords(const Song& s) {
  return !s.ownWords.empty() ||
         any(s.patterns, [](const Pattern& p) { return any(p.notes, [](const auto& ch) { return any(ch.second, [](const Note& n) { return !n.word.empty(); }); }); });
}
bool usesControllers(const Song& s) {
  return any(s.channels, [](const Channel& c) { return !c.midiCc.empty(); });
}
// 0.7.9 plays a note effect that is switched off.
bool usesNoteFxOff(const Song& s) {
  return any(s.channels, [](const Channel& c) {
    for (size_t k = 0; k < c.noteFx.size(); ++k)
      if (!c.noteFxOn(k)) return true;
    return false;
  });
}
bool usesVideo(const Song& s) { return !s.video.empty(); }

// A new row: its predicate here, and a trigger(...) line in tests/packs/test_c080_format11.cpp.
constexpr bool (*kFormat11[])(const Song&) = {
    fxslots::usesMoreThanDefault,  // effects in slots 11 to 50
    usesSurround,                  // the project's surround, a track's place, width, Sub send and bus, folded files
    usesNoteEnvelope,              // note-triggered envelopes on the modulation board
    usesGridOnly,                  // a clip grid that stays in the Pads
    usesCompVersions,              // versions of a take group's comp
    usesNewPlugin,                 // Furrow, new controls and choices of older plugins, takes in the Scribe instrument
    movesNewControl,               // automation or a link on such a control
    usesNewTake,                   // the notes of an audio clip as Scribe 0.8.0 reads them
    usesWords,                     // words on notes, and how the song says a word
    usesControllers,               // MIDI controllers a channel sends its instrument, with their lanes
    usesNoteFxOff,                 // a note effect that is switched off
    usesVideo,                     // the song's video
};

}  // namespace

bool needsFormat11(const Song& s) {
  return any(kFormat11, [&s](bool (*uses)(const Song&)) { return uses(s); });
}

}  // namespace gl
