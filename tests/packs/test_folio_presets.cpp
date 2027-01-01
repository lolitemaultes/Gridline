// Gridline - Folio (gl.waveprogram) factory presets: there are 3 to 5 of them with unique names; each is a
// whole program in the plugin data that plays only built-in sounds (no user files), reads and writes back
// unchanged, and renders finite, audible, block-size independent audio after a note on; the presets sound
// different from each other and together use the program's features (zones, filters, LFOs, the delay, chorus
// and reverb buses, the three play modes, loop modes, mute and trigger groups). The default state is the one
// the presets were added to (empty data, the same knob defaults), so a new Folio sounds as before.
//
// Dev mode (not run by ctest):
//   gridline_test_folio_presets --levels   per preset: peak and hash of the test render, and the choke levels
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/Sample.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/samplers/dwave.h"
#include "../Check.h"

using namespace gl;
using namespace gl::packs::samplers::dw;

namespace {

const char* const kType = "gl.waveprogram";

struct Ev {
  int at;
  bool on;
  uint32_t id;
  double pitch;
};
struct Out {
  std::vector<float> L, R;
  bool finite = true;
  float peak = 0;
};

Out render(const PluginState& st, const std::vector<Ev>& evs, int total, int block, int64_t key = -1) {
  Out o;
  o.L.assign(static_cast<size_t>(total), 0.f);
  o.R.assign(static_cast<size_t>(total), 0.f);
  auto g = packs::createGenerator(st.type);
  if (!g) {
    o.finite = false;
    return o;
  }
  if (key >= 0) g->setInstanceKey(static_cast<uint32_t>(key));  // the channel, as the program builder tells it
  ChannelAux aux;
  packs::prepareAux(st, aux);
  g->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    for (const Ev& e : evs)
      if (e.at >= pos && e.at < pos + n) {
        if (e.on) g->noteOn(e.id, e.pitch, 0.9f, e.at - pos);
        else g->noteOff(e.id, e.at - pos);
      }
    g->process(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
  }
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
  return o;
}

// Two overlapping notes (C4, G4), the first released at half a second: one second at 48 kHz.
const std::vector<Ev> kTwoNotes = {{0, true, 1, 60.0}, {64, true, 2, 67.0}, {24000, false, 1, 60.0}, {36000, false, 2, 67.0}};

uint64_t hashOf(const Out& o) {
  uint64_t h = 1469598103934665603ull;
  for (size_t i = 0; i < o.L.size(); ++i)
    for (float v : {o.L[i], o.R[i]}) {
      uint32_t b;
      std::memcpy(&b, &v, 4);
      h = (h ^ b) * 1099511628211ull;
    }
  return h;
}

// The Folio knob defaults the presets were added to (dwave_info.cpp before the presets).
const float kDefaults[DwCount] = {1, 0, 0.1f, 1, 0, 0.1f, 1, 0, 0.75f, 0.75f, 0.5f, 0.75f, 0.25f, 0.5f, 0.75f, 0.25f,
                                  0.25f, 0.5f, 0.25f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

// The open hat alone, and choked by the closed hat after 0.2 s: the peak of the left channel 0.3..0.45 s.
// The buses are switched off so the reverb tail of the hits does not hide the choke.
void chokeLevels(const PluginState& wet, float& alone, float& choked) {
  PluginState st = wet;
  DwProgram p;
  if (parseProgram(st.data, p)) p.delayOn = p.revOn = p.choOn = false, st.data = formatProgram(p);
  const Out a = render(st, {{0, true, 1, 66.0}}, 24000, 256);
  const Out b = render(st, {{0, true, 1, 66.0}, {9600, true, 2, 64.0}, {9700, false, 2, 64.0}}, 24000, 256);
  alone = choked = 0;
  for (size_t k = 14400; k < 21600; ++k) alone = std::max(alone, std::fabs(a.L[k])), choked = std::max(choked, std::fabs(b.L[k]));
}

bool isKit(const PluginState& st) {
  DwProgram p;
  return parseProgram(st.data, p) && p.zones.size() >= 8;
}

}  // namespace

int main(int argc, char** argv) {
  const PluginInfo* info = findPlugin(kType);
  if (argc > 1 && std::strcmp(argv[1], "--levels") == 0) {
    if (!info) return 1;
    for (size_t i = 0; i < info->presets.size(); ++i) {
      const PluginState st = presetState(*info, i);
      const Out o = render(st, kTwoNotes, 48000, 256);
      std::printf("%-22s peak %.4f hash %016llx\n", info->presets[i].name.c_str(), static_cast<double>(o.peak),
                  static_cast<unsigned long long>(hashOf(o)));
      if (isKit(st)) {
        for (int key = 60; key <= 67; ++key)
          std::printf("   key %d peak %.4f\n", key, static_cast<double>(render(st, {{0, true, 1, double(key)}}, 24000, 256).peak));
        float a, b;
        chokeLevels(st, a, b);
        std::printf("   open hat alone %.4f choked %.4f\n", static_cast<double>(a), static_cast<double>(b));
      }
    }
    const Out d = render(defaultPluginState(kType), kTwoNotes, 48000, 256);
    std::printf("%-22s peak %.4f hash %016llx\n", "(default)", static_cast<double>(d.peak), static_cast<unsigned long long>(hashOf(d)));
    return 0;
  }

  expect(info != nullptr, "Folio is registered");
  if (!info) return finish();

  // The default state: empty data (the built-in tone) and the same 32 knob defaults as before the presets.
  {
    const PluginState d = defaultPluginState(kType);
    bool same = d.params.size() == static_cast<size_t>(DwCount) && d.data.empty() && info->defaultData.empty();
    for (int k = 0; same && k < DwCount; ++k) same = d.params[static_cast<size_t>(k)] == kDefaults[k];
    expect(same, "the default state is unchanged (empty program data, the same knob defaults)");
    const Out a = render(d, kTwoNotes, 48000, 256);
    PluginState e;
    e.type = kType;
    e.params.assign(kDefaults, kDefaults + DwCount);
    const Out b = render(e, kTwoNotes, 48000, 256);
    expect(a.finite && a.peak > 1e-3f && hashOf(a) == hashOf(b), "the default state renders bit-identical to the pre-preset defaults");
  }

  const size_t n = info->presets.size();
  expect(n == 16, "Folio has 16 factory presets (K-481 batch 10)");
  std::set<std::string> names;
  for (const auto& p : info->presets) names.insert(p.name);
  expect(names.size() == n && !names.count(""), "preset names are unique and not empty");

  // Feature coverage across the presets.
  bool delay = false, chorus = false, reverb = false, ping = false, mode[3] = {}, filter = false, progLfo = false, zoneLfo = false;
  bool multiZone = false, mute = false, roundRobin = false, loop[5] = {}, drive = false, insert = false, glide = false;
  std::vector<uint64_t> hashes;
  for (size_t i = 0; i < n; ++i) {
    const std::string& name = info->presets[i].name;
    const PluginState st = presetState(*info, i);
    DwProgram p;
    const bool parsed = parseProgram(st.data, p);
    expect(parsed && !p.zones.empty() && formatProgram(p) == st.data, (name + ": the program reads and writes back unchanged").c_str());
    expect(p.name == name, (name + ": the program carries the preset's name").c_str());
    bool builtIn = !p.zones.empty();
    for (const DwZone& z : p.zones) builtIn = builtIn && z.path.rfind("builtin:", 0) == 0 && sampleCache().get(z.path) != nullptr;
    expect(builtIn, (name + ": every zone plays a built-in sound (no user files)").c_str());
    PluginState norm = st;
    normalizePluginState(norm);
    expect(norm.params == st.params && norm.data == st.data, (name + ": the preset state is already normal").c_str());

    const Out o = render(st, kTwoNotes, 48000, 256);
    expect(o.finite && o.peak > 1e-2f && o.peak < 2.0f, (name + ": finite, audible audio after note on").c_str());
    const Out a = render(st, kTwoNotes, 24000, 64), b = render(st, kTwoNotes, 24000, 997);
    float diff = 0;
    for (size_t k = 0; k < a.L.size(); ++k) diff = std::max({diff, std::fabs(a.L[k] - b.L[k]), std::fabs(a.R[k] - b.R[k])});
    expect(diff < 1e-4f, (name + ": the same sound in blocks of 64 and 997 frames").c_str());
    const Out s = render(st, {}, 4096, 256);
    expect(s.finite && s.peak < 1e-5f, (name + ": silent without notes (the reverb's anti-denormal floor aside)").c_str());
    if (s.peak >= 1e-5f) std::printf("# silent peak %g\n", static_cast<double>(s.peak));
    hashes.push_back(hashOf(o));

    delay = delay || p.delayOn, chorus = chorus || p.choOn, reverb = reverb || p.revOn, ping = ping || p.pingPong;
    mode[std::clamp(p.playMode, 0, 2)] = true;
    drive = drive || p.driveOn[0] || p.driveOn[1];
    multiZone = multiZone || p.zones.size() > 1;
    for (int g = 0; g < 100; ++g) roundRobin = roundRobin || p.trig[static_cast<size_t>(g)].type != 0;
    glide = glide || st.params[DwGlide] > 0;
    for (const DwZone& z : p.zones) {
      filter = filter || z.f[0].type != 0 || z.f[1].type != 0;
      mute = mute || z.muteGroup != 0;
      loop[std::clamp(z.loopMode, 0, 4)] = true;
      for (bool on : z.fxOn) insert = insert || on;
      for (const DwSlot& sl : z.slot) {
        if (sl.dst <= 0 || sl.amt == 0.5f) continue;
        progLfo = progLfo || sl.src == 5 || sl.src == 6;
        zoneLfo = zoneLfo || sl.src == 11 || sl.src == 12;
      }
    }
  }
  std::vector<uint64_t> uniq = hashes;
  std::sort(uniq.begin(), uniq.end());
  expect(std::unique(uniq.begin(), uniq.end()) == uniq.end(), "every preset sounds different");
  expect(delay && chorus && reverb && ping, "the presets use the delay (with ping-pong), chorus and reverb buses");
  expect(mode[0] && mode[1] && mode[2], "the presets use the poly, mono and legato play modes");
  expect(filter && progLfo && zoneLfo, "the presets use zone filters, program LFOs and zone LFOs");
  expect(multiZone && mute && roundRobin, "the presets use several zones, a mute group and a round-robin trigger group");
  expect(loop[1] && loop[2] && loop[3] && loop[4], "the presets use the one-shot, forward, sustained and bounce loops");
  expect(drive && insert && glide, "the presets use a drive, a zone insert effect and glide");

  // The kit: every key of its octave plays, and the closed hat chokes the open hat (mute group).
  bool kit = false;
  for (size_t i = 0; i < n; ++i) {
    const PluginState st = presetState(*info, i);
    if (!isKit(st)) continue;
    kit = true;
    bool all = true;
    for (int key = 60; key <= 67; ++key) {
      const Out o = render(st, {{0, true, 1, static_cast<double>(key)}, {2400, false, 1, static_cast<double>(key)}}, 24000, 256);
      all = all && o.finite && o.peak > 1e-2f;
    }
    expect(all, (info->presets[i].name + ": every key from C4 to G4 plays a sound").c_str());
    float alone = 0, choked = 0;
    chokeLevels(st, alone, choked);
    expect(alone > 1e-3f && choked < alone * 0.1f, (info->presets[i].name + ": the closed hat chokes the open hat").c_str());
    // Random choices (the hats' random brightness, the round-robin snares): the same channel draws the
    // same ones in every render; two channels do not play them in lockstep.
    std::vector<Ev> hits;
    for (int k = 0; k < 8; ++k) {
      const uint32_t id = static_cast<uint32_t>(10 + 2 * k);
      hits.push_back({k * 3000, true, id, k % 2 ? 62.0 : 64.0});
      hits.push_back({k * 3000 + 1200, false, id, k % 2 ? 62.0 : 64.0});
    }
    const Out c1 = render(st, hits, 24000, 256, 7), c1again = render(st, hits, 24000, 333, 7), c2 = render(st, hits, 24000, 256, 8);
    float same = 0, apart = 0;
    for (size_t k = 0; k < c1.L.size(); ++k) {
      same = std::max({same, std::fabs(c1.L[k] - c1again.L[k]), std::fabs(c1.R[k] - c1again.R[k])});
      apart = std::max({apart, std::fabs(c1.L[k] - c2.L[k]), std::fabs(c1.R[k] - c2.R[k])});
    }
    std::printf("# %s: one channel twice (blocks 256 / 333) %g, two channels %g\n", info->presets[i].name.c_str(), static_cast<double>(same),
                static_cast<double>(apart));
    expect(c1.finite && c1.peak > 1e-2f && same < 1e-4f, (info->presets[i].name + ": one channel makes the same random choices in every render").c_str());
    expect(c2.finite && apart > 1e-3f, (info->presets[i].name + ": two channels do not make the same random choices in lockstep").c_str());
  }
  expect(kit, "one preset is a kit");
  return finish();
}
