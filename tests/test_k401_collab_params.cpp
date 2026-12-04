// Gridline - K-401 review: a control edit in a made-over plugin editor and its undo reach a
// collaborator. The editors change a parameter the way a knob or graph drag does (setParam with
// merge while dragging, endGesture on release); this checks, for every reviewed plugin, that
// the other person sees the new value and then the old one again after one undo. Two peers wired
// together in memory (tests/collab/CollabSim.h), fixed seed.
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "core/HeldFeatures.h"
#include "Check.h"
#include "collab/CollabSim.h"
#include "collab/LocalState.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/Params.h"
#include "core/FlexStandin.h"
#include "core/Project.h"
#include "packs/creative/creative.h"
#include "packs/models/drums.h"
#include "packs/dynamics/dynamics.h"
#include "packs/models/metal.h"
#include "packs/models/models.h"
#include "packs/modulation/g2_model.h"
#include "packs/modulation/modulation.h"
#include "packs/samplers/dwave_edit.h"
#include "packs/samplers/samplers.h"
#include "packs/spacefx/spacefx.h"
#include "packs/spectral/spectral.h"
#include "packs/utility/utility.h"
#include "packs/synths/dco.h"
#include "packs/synths/gms.h"
#include "packs/synths/hex.h"
#include "packs/synths/matrixfm.h"
#include "packs/synths/synths.h"
#include "packs/synths/va.h"
#include "packs/utility/utility.h"

using namespace gl;
using namespace gl::collab;
using namespace sim;

namespace {

struct Pair {
  Clock clock;
  Net net;
  Peer a, b;
  explicit Pair(uint32_t seed) : net(seed) {
    a.label = "Alex";
    b.label = "Sam";
    for (Peer* p : {&a, &b}) p->id = crypto::Identity::generate();
    a.doc.reset(makeEmptySong());
    a.folder = tmpDir("k401_collab_a");
    b.folder = tmpDir("k401_collab_b");
    std::string err;
    a.s = Session::create(a.doc, config(a.folder, a.id, a.label, &clock), &err);
    net.add(&a);
    b.s = Session::join(b.doc, config(b.folder, b.id, b.label, &clock), ticketOf(*a.s), &err);
    a.s->admitMember(memberOf(b));
    net.add(&b);
    net.connect(&a, &b);
    sync();
  }
  void sync() { settle(net, {&a, &b}, clock); }
};

double paramOf(const Peer& p, ParamId pid) {
  const std::optional<double> v = getParam(p.doc.song(), pid);
  return v ? *v : std::nan("");
}

// A value well away from the current one, inside the range: a quarter of the travel further.
double otherValue(const ParamDesc& d, double cur) {
  const double span = d.max - d.min;
  double v = cur + span * 0.25;
  if (v > d.max) v = cur - span * 0.25;
  if (d.kind == ParamKind::Choice || d.kind == ParamKind::Toggle) v = std::round(v);
  if (v == cur) v = (cur == d.max) ? d.min : d.max;
  return v;
}

}  // namespace

int main() {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its engine and editor
  const std::vector<std::string> generators = {"gl.synth", "gl.acid", "gl.sampler", "gl.keys", "gl.pads",
                                               "gl.analog", "gl.sawswarm", "gl.fm", "gl.wavetable", "gl.warmsynth",
                                               "gl.matrixfm", "gl.gms", "gl.midiout", "gl.pixeltone", "gl.fingerbass",
                                               "gl.waveprogram", "gl.multisampler", "gl.flex", "gl.dcosynth", "gl.fmduo",
                                               "gl.hexsynth", "gl.twinva", "gl.pocketsynth", "gl.samplekeys", "gl.drumkit",
                                               "gl.kicksculpt", "gl.membranekit", "gl.membranepad", "gl.sweepkick", "gl.plucker",
                                               "gl.twinstring", "gl.stepbass",
                                               // round 21, batch 2
                                               "gl.imagesynth", "gl.spectramorph", "gl.grainscan", "gl.splinescratch",
                                               // round 22, group one
                                               "gl.patchplayer", "gl.keyctl", "gl.cvctl", "gl.cvin", "gl.envctl", "gl.scribe",
                                               "gl.turntable"};
  const std::vector<std::string> effects = {"gl.comp", "gl.dist", "gl.flanger", "gl.phaser", "gl.bitcrush",
                                            "gl.multiband", "gl.gate", "gl.transient", "gl.waveshaper",
                                            "gl.filter", "gl.chorus", "gl.convolver", "gl.hall", "gl.vocoder",
                                            "gl.pitcher", "gl.master", "gl.emphasis", "gl.amprack", "gl.effector",
                                            "gl.shaper", "gl.utility", "gl.hwinsert", "gl.enhance", "gl.overdrive",
                                            "gl.multidelay", "gl.banddelay", "gl.ensemble", "gl.bbdchorus", "gl.swirl",
                                            "gl.vphaser", "gl.pitch", "gl.spread", "gl.octafilter", "gl.fastdist",
                                            // round 21, batch 2
                                            "gl.scratcher", "gl.meter", "gl.spectro", "gl.clock",
                                            // round 21, batch 3
                                            "gl.eq", "gl.drawneq", "gl.bankeq", "gl.freefilter", "gl.fastlp", "gl.bassboost",
                                            "gl.limiter", "gl.transplit",
                                            // round 21 batch 4
                                            "gl.squeeze", "gl.reverb", "gl.hitloop", "gl.pocketrack", "gl.splitter",
                                            "gl.stereomatrix", "gl.mute",
                                            // round 22: the controllers and routing plugins
                                            "gl.peakctl", "gl.xyctl", "gl.xyzctl", "gl.formulactl", "gl.surface", "gl.send",
                                            "gl.bussend", "gl.busreturn",
                                            // round 22, group one
                                            "gl.turntablefx", "gl.scduck"};
  // The tool editors (batch 15): the switch each one's app test clicks (index into the parameters).
  const std::vector<std::pair<std::string, int>> toolSwitches = {{"gl.midiout", 7}, {"gl.pixeltone", 5}, {"gl.shaper", 81}, {"gl.utility", 10},
                                                                 {"gl.hwinsert", 2}, {"gl.enhance", 1}, {"gl.overdrive", 3},
                                                                 // The drum and string model editors: the engine switches (Sweep Kick, Membrane
                                                                 // Pad, Twin String), Pluck Model's Even decay.
                                                                 {"gl.sweepkick", 7}, {"gl.membranepad", 39},
                                                                 {"gl.twinstring", 114}, {"gl.plucker", 2},
                                                                 // Drum Model's kit limiter, Membrane Kit's EQ switch, Step Bass's distortion switch.
                                                                 {"gl.drumkit", 6}, {"gl.membranekit", 707}, {"gl.stepbass", 27}};
  // Round 21 batch 2: the switch each editor's app test clicks.
  const std::vector<std::pair<std::string, int>> b21bSwitches = {
      {"gl.imagesynth", packs::models::ImSource},       {"gl.spectramorph", packs::models::metal::SmChorusOn},
      {"gl.grainscan", packs::models::metal::GsLoop},   {"gl.splinescratch", packs::models::metal::SsContinuous},
      {"gl.scratcher", packs::spectral::ScMotor},     {"gl.meter", packs::utility::LmTruePeak},
      {"gl.spectro", packs::utility::SgStereo},           {"gl.clock", packs::utility::CkDisplay},
      // Round 22 group one (the switch each editor's app test clicks, k401_r22g1_app): Patch Player Mono, Keyboard
      // Mod note-off value, Voltage Out on, Voltage In retrigger, Envelope Mod continuous and its engine, Scribe
      // bypass, Turntable hold (both types), Ducker listen.
      {"gl.patchplayer", 11}, {"gl.keyctl", 2}, {"gl.cvctl", 0}, {"gl.cvin", 36}, {"gl.envctl", 112}, {"gl.envctl", 113},
      {"gl.scribe", 0}, {"gl.turntable", 6}, {"gl.turntablefx", 6}, {"gl.scduck", 6}};
  Pair t(401);
  for (const std::string& type : generators) {
    t.a.doc.addChannel(type, type);
    t.sync();
  }
  // Eight effects per insert track (a track has ten slots).
  expect(t.a.doc.song().mixer.size() > 1 + (effects.size() - 1) / 8, "insert tracks to hold the effects");
  auto trackOf = [&](size_t i) { return t.a.doc.song().mixer[1 + i / 8].id; };
  auto slotOf = [](size_t i) { return static_cast<int>(i % 8); };
  for (size_t i = 0; i < effects.size(); ++i) {
    expect(t.a.doc.setSlotPlugin(trackOf(i), slotOf(i), effects[i]), (effects[i] + ": placed in a slot").c_str());
    t.sync();
  }

  auto check = [&](const std::string& type, ParamId pid, const ParamDesc& d) {
    const double before = paramOf(t.a, pid);
    const double target = otherValue(d, before);
    // A drag: several merged moves, then the release.
    for (int s = 1; s <= 4; ++s) t.a.doc.setParam(pid, before + (target - before) * s / 4.0, true);
    t.a.doc.endGesture();
    t.sync();
    const double seen = paramOf(t.b, pid);
    // This studio's own settings (a Hardware Insert's wiring) stay on each computer: the edit is not sent.
    const PluginInfo* pi = findPlugin(type);
    const size_t index = static_cast<size_t>(&d - pi->params.data());
    if (collab::isSessionParam(type, index))
      expect(std::abs(paramOf(t.a, pid) - before) > 1e-9 && std::abs(seen - before) < 1e-6,
             (type + " " + d.name + ": this studio's own setting stays on this computer").c_str());
    else
      expect(std::abs(seen - paramOf(t.a, pid)) < 1e-6 && std::abs(seen - before) > 1e-9, (type + " " + d.name + ": the edit reaches the collaborator").c_str());
    t.a.doc.undo();
    t.sync();
    expect(std::abs(paramOf(t.b, pid) - before) < 1e-6, (type + " " + d.name + ": one undo takes it back for the collaborator too").c_str());
  };

  for (const std::string& type : generators) {
    const Channel* ch = nullptr;
    for (const Channel& c : t.a.doc.song().channels)
      if (c.plugin.type == type) ch = &c;
    expect(ch != nullptr, (type + ": channel present").c_str());
    if (!ch) continue;
    const ObjectId id = ch->id;
    const PluginInfo* info = findPlugin(type);
    for (int k : {0, static_cast<int>(info->params.size()) / 2}) check(type, channelPluginParam(id, k), info->params[static_cast<size_t>(k)]);
    // The synth flagships: a switch of the editor too (Isoline osc B, Warm Trio osc 3, Lattice op 1 half
    // wave, Hybrid Synth mono).
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.wavetable", packs::synths::wtOsc(1, packs::synths::WoOn)},
                                                                                    {"gl.warmsynth", packs::synths::dco::WmOsc3On},
                                                                                    {"gl.matrixfm", packs::synths::mfm::op(0, packs::synths::mfm::OpHalf)},
                                                                                    {"gl.gms", packs::synths::gms::GMono},
                                                                                    {"gl.multisampler", packs::samplers::MsFilterType},
                                                                                    {"gl.multisampler", packs::samplers::MsPlayMode},
                                                                                    {"gl.flex", flex::DlyOn},
                                                                                    {"gl.flex", flex::PTemplate},
                                                                                    {"gl.dcosynth", packs::synths::dco::DcDco1Pulse},
                                                                                    {"gl.hexsynth", packs::synths::hex::HxLfo1Free},
                                                                                    {"gl.twinva", packs::synths::va::TwDlyOn}})
      if (swType == type) {
        const ParamKind kind = info->params[static_cast<size_t>(sw)].kind;
        // (The stand-in's on switches keep the original preset's stored 0..1 values: on from 0.5.)
        expect(kind == ParamKind::Toggle || kind == ParamKind::Choice || type == "gl.flex", (type + ": the switch is a toggle or a choice").c_str());
        check(type, channelPluginParam(id, sw), info->params[static_cast<size_t>(sw)]);
      }
    for (const auto& [swType, sw] : toolSwitches)
      if (swType == type) check(type, channelPluginParam(id, sw), info->params[static_cast<size_t>(sw)]);
    for (const auto& [swType, sw] : b21bSwitches)
      if (swType == type) check(type, channelPluginParam(id, sw), info->params[static_cast<size_t>(sw)]);
  }
  // Edits of the plugin data from an editor (Folio's program switches, the Multisampler's zone fields): one
  // state edit (setPluginState: editChannel), seen by the collaborator, one undo takes it back.
  auto checkData = [&](const std::string& type, const char* what, const std::function<bool(std::string&)>& edit) {
    const Channel* ch = nullptr;
    for (const Channel& c : t.a.doc.song().channels)
      if (c.plugin.type == type) ch = &c;
    if (!ch) return;
    const ObjectId id = ch->id;
    const std::string before = ch->plugin.data;
    std::string next = before;
    expect(edit(next) && next != before, (type + " " + what + ": the edit changes the data").c_str());
    t.a.doc.editChannel(id, what, [&](Channel& c) { c.plugin.data = next; });
    t.sync();
    auto dataOf = [&](const Peer& p) {
      for (const Channel& c : p.doc.song().channels)
        if (c.id == id) return c.plugin.data;
      return std::string("(missing)");
    };
    expect(dataOf(t.b) == next, (type + " " + what + ": the edit reaches the collaborator").c_str());
    t.a.doc.undo();
    t.sync();
    expect(dataOf(t.b) == before && dataOf(t.a) == before, (type + " " + what + ": one undo takes it back for the collaborator too").c_str());
  };
  checkData("gl.waveprogram", "delay bus switch", [](std::string& d) {
    return packs::samplers::dw::editProgram(d, [](packs::samplers::dw::DwProgram& p) { p.delayOn = !p.delayOn; });
  });
  checkData("gl.waveprogram", "play mode", [](std::string& d) {
    return packs::samplers::dw::editProgram(d, [](packs::samplers::dw::DwProgram& p) { p.playMode = 2; });
  });
  checkData("gl.multisampler", "zone loop mode", [](std::string& d) {
    packs::samplers::ZoneMap m = packs::samplers::parseZoneMap(d);
    if (m.zones.empty()) return false;
    m.zones[0].loop = m.zones[0].loop == packs::samplers::LoopBounce ? packs::samplers::LoopForward : packs::samplers::LoopBounce;
    d = packs::samplers::serializeZoneMap(m);
    return true;
  });
  checkData("gl.multisampler", "zone tune", [](std::string& d) {
    packs::samplers::ZoneMap m = packs::samplers::parseZoneMap(d);
    if (m.zones.empty()) return false;
    m.zones[0].tune += 25.0f;
    d = packs::samplers::serializeZoneMap(m);
    return true;
  });
  // The drum and string model editors' sequencers: a step of Membrane Kit's pattern, a step of Step Bass's
  // sequence (the bank text).
  checkData("gl.membranekit", "edit drum pattern", [](std::string& d) {
    packs::models::dr::KitData k;
    packs::models::dr::decodeKitData(d, k);
    k.pattern[0].cell[0][3] = static_cast<uint8_t>(k.pattern[0].cell[0][3] ^ 0x80);
    if (k.pattern[0].length == 0) k.pattern[0].length = 16;
    d = packs::models::dr::encodeKitData(k);
    return true;
  });
  checkData("gl.stepbass", "edit bass sequence", [](std::string& d) {
    d += "seq 0 12 125 48:1:1:0 | test\n";
    return true;
  });
  for (size_t i = 0; i < effects.size(); ++i) {
    const PluginInfo* info = findPlugin(effects[i]);
    for (int k : {0, static_cast<int>(info->params.size()) / 2})
      check(effects[i], slotParam(trackOf(i), slotOf(i), k), info->params[static_cast<size_t>(k)]);
    // The space and spectral effects: a switch of the editor too (Convolver normalize, Cloister limiter,
    // Cipher denoise, Plumb keep formants).
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.convolver", packs::spacefx::CvNormalize},
                                                                                    {"gl.hall", packs::spacefx::HvLimiter},
                                                                                    {"gl.vocoder", packs::spectral::VxDenoise},
                                                                                    {"gl.pitcher", packs::spectral::PcPreserve}})
      if (swType == effects[i]) {
        expect(info->params[static_cast<size_t>(sw)].kind == ParamKind::Toggle, (effects[i] + ": the switch is a toggle").c_str());
        check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
      }
    // The dynamics and multi-effect editors: a switch of the editor too (Crest linear phase, Loudness true
    // peak, Pedal Rack soft clip, Multi FX bypass).
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.master", packs::dynamics::MsRef0 + packs::dynamics::MrLin},
                                                                                    {"gl.emphasis", packs::dynamics::EmTruePeak},
                                                                                    {"gl.amprack", packs::dynamics::RkSoftClip},
                                                                                    {"gl.effector", packs::dynamics::EfRawBypass}})
      if (swType == effects[i]) {
        expect(info->params[static_cast<size_t>(sw)].kind == ParamKind::Toggle || info->params[static_cast<size_t>(sw)].max == 1,
               (effects[i] + ": the switch is a two-state parameter").c_str());
        check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
      }
    for (const auto& [swType, sw] : toolSwitches)
      if (swType == effects[i]) check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
    for (const auto& [swType, sw] : b21bSwitches)
      if (swType == effects[i]) check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
    // The delay, modulation, pitch, stereo, filter and clip editors: a switch of the editor too.
    using namespace packs;
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.multidelay", spacefx::MdOversample},
                                                                                {"gl.banddelay", spacefx::BdKeepPitch},
                                                                                {"gl.ensemble", spacefx::EnModel},
                                                                                {"gl.bbdchorus", spacefx::BcMonoIn},
                                                                                {"gl.swirl", spacefx::SwModel},
                                                                                {"gl.vphaser", spacefx::VpHq},
                                                                                {"gl.pitch", spectral::PsEngine},
                                                                                {"gl.spread", spectral::SrPreMonitor},
                                                                                {"gl.octafilter", creative::unitParam(0, creative::UAlt)},
                                                                                {"gl.fastdist", dynamics::FdClassic}})
      if (swType == effects[i]) check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
    // The EQ, filter and dynamics editors (round 21, batch 3): a switch of the editor and the parameters its graph
    // drags (Parametric EQ band 5, Curve EQ point A12 and the morph pad, Morph EQ band 16, the filters' points),
    // and the Limiter's Knee.
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.eq", pp::EqHQ},
                                                                                {"gl.eq", pp::eqParam(4, pp::EqFreq)},
                                                                                {"gl.eq", pp::eqParam(4, pp::EqGain)},
                                                                                {"gl.eq", pp::eqFl(4, pp::EqWidth)},
                                                                                {"gl.drawneq", utility::CePhase},
                                                                                {"gl.drawneq", utility::cePoint(0, 11)},
                                                                                {"gl.drawneq", utility::CeMorphX},
                                                                                {"gl.drawneq", utility::CeMorphY},
                                                                                {"gl.bankeq", utility::BqOversample},
                                                                                {"gl.bankeq", utility::bqValue(0, 0, 15)},
                                                                                {"gl.freefilter", utility::FfDc},
                                                                                {"gl.freefilter", utility::FfFreq},
                                                                                {"gl.freefilter", utility::FfQK},
                                                                                {"gl.fastlp", utility::QlModel},
                                                                                {"gl.fastlp", utility::QlCutK},
                                                                                {"gl.fastlp", utility::QlResK},
                                                                                {"gl.bassboost", utility::BbModel},
                                                                                {"gl.bassboost", utility::BbFreq},
                                                                                {"gl.limiter", pp::LimSafety},
                                                                                {"gl.limiter", pp::LimCompKnee},
                                                                                {"gl.transplit", dynamics::TsLookahead},
                                                                                {"gl.transplit", dynamics::TsModel}})
      if (swType == effects[i]) check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
    // Round 21 batch 4: each editor's switch (Pinch and Band Splitter engine, Reverb model, Hit Repeater
    // look-ahead, Pocket FX slot on, Stereo Matrix engine, Mute).
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.squeeze", dynamics::SqModel},
                                                                                {"gl.reverb", gl::pp::RvbModel},
                                                                                {"gl.hitloop", dynamics::HlLookahead},
                                                                                {"gl.pocketrack", dynamics::pkParam(0, dynamics::PkP0)},
                                                                                {"gl.splitter", spectral::SpModel},
                                                                                {"gl.stereomatrix", utility::SmClassic},
                                                                                {"gl.mute", utility::MuMute}})
      if (swType == effects[i]) check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
    // Round 22: each controller and routing editor's switches and the parameters its pads drag (Peak Follower's
    // engine and Mute audio, the pads' hand and Invert Y, the Control Deck's pad and Smooth, the Mixer Send's
    // numbering and target, the bus switches).
    for (const auto& [swType, sw] : std::vector<std::pair<std::string, int>>{{"gl.peakctl", modulation::PkModel},
                                                                                {"gl.peakctl", modulation::PkMute},
                                                                                {"gl.peakctl", modulation::LfShape},
                                                                                {"gl.xyctl", modulation::XyX},
                                                                                {"gl.xyctl", modulation::XyY},
                                                                                {"gl.xyctl", modulation::XyInvertY},
                                                                                {"gl.xyzctl", modulation::XzZ},
                                                                                {"gl.formulactl", modulation::FmSmooth},
                                                                                {"gl.surface", modulation::SfSmooth},
                                                                                {"gl.surface", modulation::surfaceParam(14)},
                                                                                {"gl.surface", modulation::surfaceParam(40)},
                                                                                {"gl.send", modulation::SnRoute},
                                                                                {"gl.send", modulation::SnTarget},
                                                                                {"gl.send", modulation::SnPan},
                                                                                {"gl.bussend", modulation::BsBus},
                                                                                {"gl.busreturn", modulation::BrBus}})
      if (swType == effects[i]) check(effects[i], slotParam(trackOf(i), slotOf(i), sw), info->params[static_cast<size_t>(sw)]);
  }
  // Round 22: the edits the controller and routing editors make to a whole slot state in one step (setPluginState:
  // editMixerTrack): the formula, the Control Deck inspector's type, name and rows, the Mixer Send's numbering
  // switch (route and target together). Seen by the collaborator; one undo takes it back for both.
  auto checkSlot = [&](const std::string& type, const char* what, const std::function<void(PluginState&)>& edit) {
    size_t i = 0;
    while (i < effects.size() && effects[i] != type) ++i;
    expect(i < effects.size(), (type + ": in a slot").c_str());
    if (i >= effects.size()) return;
    const ObjectId tr = trackOf(i);
    const size_t sl = static_cast<size_t>(slotOf(i));
    auto stateOf = [&](const Peer& p) {
      for (const MixerTrack& m : p.doc.song().mixer)
        if (m.id == tr && sl < m.slots.size()) return jsonCompact(pluginStateToJson(m.slots[sl].plugin));
      return std::string("(missing)");
    };
    const std::string before = stateOf(t.a);
    PluginState ns;
    for (const MixerTrack& m : t.a.doc.song().mixer)
      if (m.id == tr) ns = m.slots[sl].plugin;
    edit(ns);
    t.a.doc.editMixerTrack(tr, what, [&](MixerTrack& m) { m.slots[sl].plugin = ns; });
    t.sync();
    const std::string after = stateOf(t.a);
    expect(after != before, (type + " " + what + ": the edit changes the state").c_str());
    expect(stateOf(t.b) == after, (type + " " + what + ": the edit reaches the collaborator").c_str());
    t.a.doc.undo();
    t.sync();
    expect(stateOf(t.a) == before && stateOf(t.b) == before, (type + " " + what + ": one undo takes it back for the collaborator too").c_str());
  };
  checkSlot("gl.formulactl", "edit formula", [](PluginState& st) { st.data = "saw(beat) * a"; });
  checkSlot("gl.surface", "change control type", [](PluginState& st) { st.data = packs::modulation::g2::deckSetKind(st.data, 3, packs::modulation::SkToggle); });
  checkSlot("gl.surface", "rename control", [](PluginState& st) { st.data = packs::modulation::g2::deckSetLabel(st.data, 0, "Filter"); });
  checkSlot("gl.surface", "add controls", [](PluginState& st) { st.data = packs::modulation::g2::deckAddRow(st.data); });
  checkSlot("gl.send", "change target numbering", [](PluginState& st) {
    st.params[packs::modulation::SnRoute] = 1;
    st.params[packs::modulation::SnTarget] = 1;
  });
  expect(songText(t.a) == songText(t.b), "both projects end identical");
  return finish();
}
