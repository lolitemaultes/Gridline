// Gridline tests — K-484: what a single-plugin file still opens. This program holds the same registry, FL preset
// decoders and shell engine as one single file (cmake/GridlineSingles.cmake, one program per type in
// GRIDLINE_SINGLES_PARTS), so code that was cut from the file is missing here too:
//   every file       a preset FL Studio saved from the Gridline Suite plugin opens as that plugin, state for state
//   Plasma           Serum and Serum 2 presets (.SerumPreset, .fxp), an FL preset of a missing Serum 2, a project of
//                    one, and its own sounds that carry data
//   Tideline         an FL preset and a project of a missing Kickstart 2
//   Trim             an FL preset of the missing Kilohearts effect it stands in for
//   JunctionFX       makes every built-in instrument and effect, and opens the three stand-ins
//   the others       leave a missing plugin what it was, with its saved state
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "Check.h"
#include "Hermetic.h"
#include "StandinFixtures.h"
#include "core/PluginInfo.h"
#include "core/PluginStandIn.h"
#include "core/PluginSuite.h"
#include "core/Presets.h"
#include "core/Project.h"
#include "core/SuiteState.h"
#include "core/flp/FlpPresets.h"
#include "core/flp/FlpWrapper.h"
#include "core/flp/FlpWriter.h"
#include "host/HostedPlugins.h"
#include "packs/Packs.h"
#include "packs/plasma/plasma.h"
#include "plugin/SingleIdentity.h"

using namespace gl;
using namespace gl::test::standinfix;
namespace fs = std::filesystem;
namespace pl = gl::packs::plasma;

namespace {

const char* const kSerum2 = "vst3:56534558667350736572756D20320000";
const char* const kKick2 = "vst3:ABCDEF019182FAEB43614E52434E4B32";
const char* const kGain = "vst3:A7AB1651007244CC00E35A8D00748379";  // the Kilohearts effect Trim stands in for

void check(bool ok, const std::string& name) { expect(ok, (std::string(plugin::singleType()) + ": " + name).c_str()); }

std::string write(const fs::path& p, const std::vector<uint8_t>& b) {
  std::ofstream f(p, std::ios::binary);
  f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
  return p.u8string();
}

flp::Bytes recs(uint32_t version, const std::vector<std::pair<uint32_t, flp::Bytes>>& rs) {
  flp::ByteWriter w;
  w.u32(version);
  for (const auto& [id, d] : rs) w.u32(id), w.u64(d.size()), w.bytes(d);
  return w.b;
}

// A preset file (.fst) of a VST3 plugin in FL's wrapper: its class, name, maker and saved state.
std::string wrapped(const fs::path& file, const std::string& type, const std::string& name, const std::string& vendor, bool instrument,
                    const std::string& data) {
  static const size_t order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
  flp::Bytes guid(16, 0), kind(16, 0);
  for (size_t i = 0; i < 16; ++i) guid[order[i]] = static_cast<uint8_t>(std::stoul(type.substr(5 + 2 * i, 2), nullptr, 16));
  kind[0] = instrument ? 8 : 7;
  std::string comp, ctrl;
  host::decodeState(data, comp, ctrl);
  const flp::Bytes state = recs(1, {{3, flp::Bytes(comp.begin(), comp.end())}, {2, flp::Bytes(ctrl.begin(), ctrl.end())}});
  const flp::Bytes st = recs(12, {{50, kind}, {52, guid}, {54, flp::Bytes(name.begin(), name.end())}, {56, flp::Bytes(vendor.begin(), vendor.end())}, {53, state}});
  flp::ByteWriter ev;
  auto event = [&](uint8_t id, const flp::Bytes& d) {
    ev.u8(id);
    size_t n = d.size();
    do {
      ev.u8(static_cast<uint32_t>((n & 0x7F) | (n > 0x7F ? 0x80 : 0)));
      n >>= 7;
    } while (n);
    ev.bytes(d);
  };
  event(201, flp::utf16z("Fruity Wrapper"));
  event(213, st);
  flp::ByteWriter f;
  f.bytes("FLhd", 4), f.u32(6), f.u16(48), f.u16(1), f.u16(96), f.bytes("FLdt", 4), f.u32(static_cast<uint32_t>(ev.size())), f.bytes(ev.b);
  return write(file, f.b);
}

bool standsIn(const PluginState& s, const std::string& as, const std::string& type, const std::string& data) {
  if (s.type != as || !standin::isStandIn(s)) return false;
  const PluginState o = standin::originalState(s);
  return o.type == type && o.data == data;
}

// The saved Serum 2 sound read into Plasma's own parameters (StandinFixtures.h: level 0.36 of Serum's curve, filter on).
bool serumSound(const PluginState& s) {
  const auto level = static_cast<size_t>(pl::oscP(0, pl::O_Level)), filter = static_cast<size_t>(pl::filtP(0, pl::F_Enable));
  return s.params.size() > std::max(level, filter) && std::fabs(s.params[level] - 0.6f) < 0.01f && s.params[filter] > 0.5f;
}

}  // namespace

int main() {
  const fs::path tmp = fs::u8path(gl::test::hermeticTestEnv("k484-single-parts"));
  standin::setHiddenPlugins({"serum", "kickstart", "khs"});
  const std::string type = plugin::singleType();
  const PluginInfo* info = findPlugin(type);
  const suite::Member* member = suite::findMember(type);
  check(info && member, "the program holds the plugin");
  if (!info || !member) return finish();
  const bool all = type == "gl.patcherfx", plasma = type == pl::kType, tideline = type == "gl.tideline", trim = type == "gl.minitrim";

  {  // FL's preset of the Suite plugin
    PluginState st = defaultPluginState(type);
    for (size_t k = 0; k < info->params.size() && k < 8; ++k) st.params[k] = info->params[k].fromNormalized(0.37);
    normalizePluginState(st);
    const std::string f = wrapped(tmp / "own.fst", flp::suiteVst3Type(type), member->name, "Gridline", info->kind == PluginKind::Generator,
                                  host::encodeState(suitestate::stateText(st, false), ""));
    flp::PresetResult r;
    const bool ok = flp::importFlPreset(f, r) && r.kind == flp::PresetResult::Plugin;
    check(ok && r.state == st, "FL's preset of the Suite plugin opens with the exact state");
  }

  const std::string serum = serum2State(), kick = kick2State(), gain = host::encodeState("made-up", "");
  struct Missing {
    const char *type, *name, *vendor, *as;
    bool instrument, mine;
    const std::string* data;
  };
  const Missing missing[] = {{kSerum2, "Serum 2", "Xfer Records", "gl.plasma", true, plasma, &serum},
                             {kKick2, "Kickstart 2", "Nicky Romero & Cableguys", "gl.tideline", false, tideline, &kick},
                             {kGain, "kHs Gain", "Kilohearts", "gl.minitrim", false, trim, &gain}};
  for (const Missing& m : missing) {
    const std::string f = wrapped(tmp / "missing.fst", m.type, m.name, m.vendor, m.instrument, *m.data);
    flp::PresetResult r;
    const bool ok = flp::importFlPreset(f, r) && r.kind == flp::PresetResult::Plugin;
    if (m.mine || all)
      check(ok && standsIn(r.state, m.as, m.type, *m.data), std::string("FL's preset of a missing ") + m.name + " opens in its place, the original kept");
    else if (!plasma && !tideline && !trim)
      check(ok && r.state.type == m.type && r.state.data == *m.data, std::string("a missing ") + m.name + " stays what it was, with its state");
    if (m.mine && m.instrument) check(ok && serumSound(r.state), "with its sound");
  }

  // A project that names a missing plugin.
  auto opened = [](const char* t, const std::string& data) {
    PluginState s;
    s.type = t, s.data = data;
    Song song, back;
    ensureMixer(song);
    Channel c;
    c.id = song.nextId++, c.name = "Lead", c.plugin = s;
    song.channels.push_back(c);
    return songFromJson(songToJson(song), back) && !back.channels.empty() ? back.channels[0].plugin : PluginState{};
  };
  if (plasma || all) {
    const PluginState s = opened(kSerum2, serum);
    check(standsIn(s, "gl.plasma", kSerum2, serum) && serumSound(s), "a project with a missing Serum 2 opens with its sound");
    const std::string s2 = write(tmp / "Lead.SerumPreset", xferJson(serum2Body(), "Lead"));
    const std::string s1 = write(tmp / "Old.fxp", serum1Fxp({{1, 0.6f}}, "Old"));
    PluginState p;
    check(loadPreset(s2, pl::kType, p) && p.type == pl::kType && serumSound(p), "a .SerumPreset file opens with its sound");
    check(loadPreset(s1, pl::kType, p) && p.type == pl::kType && !(p == defaultPluginState(pl::kType)), "a Serum .fxp file opens");
    const auto* sounds = packs::dataPresets(pl::kType);
    check(sounds && sounds->size() == pl::factoryDataPresets().size() && !sounds->empty(), "the sounds that carry data are listed");
    // A preset without data of its own keeps the current sound's, but not its marks on the effects.
    pl::Model marked = pl::defaultModel();
    marked.fxExtra[0].v = 2;
    const std::string current = pl::modelToData(marked), kept = pl::dataForPreset("", current);
    const PluginInfo* pi = findPlugin(pl::kType);
    check(pi && kept != current && loadedPresetData(*pi, "", current) == kept, "a preset loads the data Plasma makes for it");
  } else {
    check(packs::dataPresets(type) == nullptr, "no other plugin's sounds are listed");
  }
  if (tideline || all) check(standsIn(opened(kKick2, kick), "gl.tideline", kKick2, kick), "a project with a missing Kickstart 2 opens");

  if (all) {  // it hosts them all
    int made = 0, wrong = 0;
    for (const char* suiteId : {"gridline", "mini"}) {
      for (const suite::Member& m : suite::members(suiteId)) {
        const PluginInfo* i = findPlugin(m.type);
        const bool ok = i && (i->kind == PluginKind::Generator ? createGenerator(m.type) != nullptr : createEffect(m.type) != nullptr);
        if (!ok) std::printf("# %s is not made\n", m.type.c_str());
        ++(ok ? made : wrong);
      }
    }
    check(made > 150 && wrong == 0, "makes every built-in plugin");
    ChannelAux aux;
    PluginState kerf = defaultPluginState("gl.sampler");
    check(packs::prepareBuiltin(kerf, aux) && aux.samples.size() == 1, "prepares the built-in samplers' sounds");
  }
  return finish();
}
