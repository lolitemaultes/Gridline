// Gridline - the redrawn instrument and controller editors of round 22, group one (Patch Player gl.patchplayer,
// Keyboard Mod gl.keyctl, Voltage Out gl.cvctl, Voltage In gl.cvin, Envelope Mod gl.envctl, Scribe gl.scribe,
// Turntable gl.turntablefx and gl.turntable, Sidechain Ducker gl.scduck): the editors change the drawing only.
// This checks that every plugin keeps its parameters (count, names, ranges, defaults), that the redrawn editors
// take the plugin header's title band, that the default state, every factory preset and a state with every
// parameter away from its default play finite, block-size independent audio and controller outputs, that old
// (short) states normalise, and that the laws the editors draw follow the engines.
//
// Dev mode (not run by ctest), used to prove that the sound did not change:
//   gridline_test_k401_r22g1 --hashes <dir>   one line per type and state: a hash of the rendered audio and of the
//                                             controller outputs after every block (run with the build before
//                                             and after the editor change and compare the two outputs); <dir>
//                                             takes the test SoundFont and the test audio file
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "../../src/core/HeldFeatures.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/PluginParams.h"
#include "../../src/core/Project.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/modulation/duck_graph.h"
#include "../../src/packs/modulation/modulation.h"
#include "../../src/packs/samplers/patchplayer.h"
#include "../Check.h"
#include "sf2_bank.h"

using namespace gl;
namespace duckgraph = gl::packs::modulation::duckgraph;

namespace {

struct Kind {
  const char* type;
  bool effect;
};
const Kind kTypes[] = {{"gl.patchplayer", false}, {"gl.keyctl", false},  {"gl.cvctl", false},     {"gl.cvin", false}, {"gl.envctl", false},
                       {"gl.scribe", false},      {"gl.turntable", false}, {"gl.turntablefx", true}, {"gl.scduck", true}};

std::string gFont, gWav;

struct Out {
  std::vector<float> L, R, ctl;
  bool finite = true;
  float peak = 0;
};

// A test signal: a decaying two-tone burst every 6000 frames plus a little noise (deterministic).
void signal(std::vector<float>& L, std::vector<float>& R, int total, uint32_t seed) {
  L.assign(static_cast<size_t>(total), 0.f);
  R.assign(static_cast<size_t>(total), 0.f);
  for (int i = 0; i < total; ++i) {
    const int ph = i % 6000;
    const double env = std::exp(-ph / 1500.0);
    seed = seed * 1664525u + 1013904223u;
    const double nz = (static_cast<double>(seed >> 8) / 16777216.0 - 0.5) * 0.04;
    L[static_cast<size_t>(i)] = static_cast<float>(env * 0.5 * std::sin(i * 0.031) + nz);
    R[static_cast<size_t>(i)] = static_cast<float>(env * 0.5 * std::sin(i * 0.047 + 0.3) - nz);
  }
}

void scan(Out& o) {
  for (size_t i = 0; i < o.L.size(); ++i) {
    if (!std::isfinite(o.L[i]) || !std::isfinite(o.R[i])) o.finite = false;
    o.peak = std::max({o.peak, std::fabs(o.L[i]), std::fabs(o.R[i])});
  }
  for (float v : o.ctl)
    if (!std::isfinite(v)) o.finite = false;
}

// Instruments: three notes (one released half way, a later one on another key) in blocks of `block` frames at
// 48 kHz, 120 BPM, the transport playing; device inputs carry slow test voltages (Voltage In reads them).
Out renderGen(const PluginState& st, int total, int block) {
  Out o;
  o.L.assign(static_cast<size_t>(total), 0.f);
  o.R.assign(static_cast<size_t>(total), 0.f);
  auto g = packs::createGenerator(st.type);
  if (!g) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  g->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  ctx.playing = true;
  std::vector<std::vector<float>> dev(8, std::vector<float>(static_cast<size_t>(block), 0.f));
  std::vector<const float*> devp(8);
  struct Ev {
    int at;
    bool on;
    uint32_t id;
    double pitch;
  };
  const Ev evs[4] = {{0, true, 1, 60.0}, {64, true, 2, 67.0}, {total / 2, false, 1, 60.0}, {total * 3 / 4, true, 3, 48.0}};
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    for (size_t c = 0; c < dev.size(); ++c) {
      for (int i = 0; i < n; ++i) {
        const double t = static_cast<double>(pos + i) / 48000.0;
        dev[c][static_cast<size_t>(i)] = static_cast<float>(0.4 * std::sin(t * (1.3 + static_cast<double>(c)) + static_cast<double>(c)) +
                                                            (c == 1 ? (std::fmod(t * 4.0, 1.0) < 0.5 ? 0.5 : 0.0) : 0.0));
      }
      devp[c] = dev[c].data();
    }
    ctx.deviceIn = devp.data();
    ctx.deviceInCount = 8;
    ctx.tick = static_cast<double>(pos) / 48000.0 * 2.0 * ctx.ppq;
    for (const Ev& e : evs)
      if (e.at >= pos && e.at < pos + n) {
        if (e.on) g->noteOn(e.id, e.pitch, 0.8f, e.at - pos);
        else g->noteOff(e.id, e.at - pos);
      }
    g->process(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
    float c[16] = {};
    const int k = g->controlOutputs(c, 16);
    o.ctl.insert(o.ctl.end(), c, c + std::max(0, k));
  }
  scan(o);
  return o;
}

// Effects: the test signal through the effect; the Sidechain Ducker's key is a second signal on the sidechain.
Out renderFx(const PluginState& st, int total, int block) {
  Out o;
  signal(o.L, o.R, total, 22222u);
  std::vector<float> kL, kR;
  signal(kL, kR, total, 777u);
  for (int i = 0; i < total; ++i) kL[static_cast<size_t>(i)] *= (i / 9000) % 2 ? 1.8f : 0.2f;
  auto fx = packs::createEffect(st.type);
  if (!fx) {
    o.finite = false;
    return o;
  }
  ChannelAux aux;
  packs::prepareAux(st, aux);
  fx->prepareHost(st, 48000.0);
  ProcessContext ctx;
  ctx.sampleRate = 48000.0;
  ctx.tempo = 120.0;
  ctx.playing = true;
  for (int pos = 0; pos < total; pos += block) {
    const int n = std::min(block, total - pos);
    SideIo io;
    io.scL = kL.data() + pos;
    io.scR = kL.data() + pos;
    fx->setSideIo(io);
    ctx.tick = static_cast<double>(pos) / 48000.0 * 2.0 * ctx.ppq;
    fx->processAux(st, aux, ctx, o.L.data() + pos, o.R.data() + pos, n);
    float c[16] = {};
    const int k = fx->controlOutputs(c, 16);
    o.ctl.insert(o.ctl.end(), c, c + std::max(0, k));
  }
  scan(o);
  return o;
}

Out render(const Kind& k, const PluginState& st, int total, int block) { return k.effect ? renderFx(st, total, block) : renderGen(st, total, block); }

uint64_t hashOf(const Out& o) {
  uint64_t h = 1469598103934665603ull;
  auto add = [&h](float v) {
    uint32_t b;
    std::memcpy(&b, &v, 4);
    h = (h ^ b) * 1099511628211ull;
  };
  for (size_t i = 0; i < o.L.size(); ++i) add(o.L[i]), add(o.R[i]);
  for (float v : o.ctl) add(v);
  return h;
}

// A value of parameter d away from its default (deterministic).
float awayFrom(const ParamDesc& d, uint32_t salt) {
  if (d.kind == ParamKind::Choice) {
    const int n = static_cast<int>(d.choices.size());
    return n > 1 ? static_cast<float>((static_cast<int>(std::lround(d.def)) + 1 + static_cast<int>(salt % static_cast<uint32_t>(n - 1))) % n)
                 : static_cast<float>(d.def);
  }
  if (d.kind == ParamKind::Toggle) return d.def >= 0.5 ? 0.0f : 1.0f;
  const double f = 0.05 + 0.9 * static_cast<double>((salt * 2654435761u) >> 8 & 0xFFFF) / 65535.0;
  double v = d.min + (d.max - d.min) * f;
  if (std::fabs(v - d.def) < (d.max - d.min) * 0.02) v = d.min + (d.max - d.min) * (f < 0.5 ? f + 0.3 : f - 0.3);
  v = std::round(v * 1000.0) / 1000.0;
  return static_cast<float>(d.clamp(v));
}

// The file a state of this type plays (the test SoundFont, the test audio).
void attachFiles(PluginState& st) {
  if (st.type == "gl.patchplayer" && !gFont.empty()) {
    const float bank = st.params[0], patch = st.params[1];
    packs::samplers::setPatch(st, gFont, 0, 0, "");
    st.params[0] = bank, st.params[1] = patch;
  }
  if (st.type == "gl.scribe" && !gWav.empty()) st.data = gWav;
}

// The test SoundFont: three melodic patches and a kit, looped tones over key zones.
void writeFont(const std::string& path) {
  using namespace sf2t;
  Bank b;
  b.name = "Round 22 test bank";
  b.samples.push_back(sf2t::Sample{"Low", sine(4410, 40, 12000), {}, {}, 44100, 48, 0, 441, 4410, 1, 0});
  b.samples.push_back(sf2t::Sample{"High", sine(4410, 80, 12000), {}, {}, 44100, 72, 0, 441, 4410, 1, 0});
  Inst keys{"Keys", {sf2t::Zone{}.g(ReleaseVolEnv, -1200).g(SampleModes, 1), sf2t::Zone{}.range(KeyRange, 0, 63).g(SampleId, 0),
                     sf2t::Zone{}.range(KeyRange, 64, 127).g(SampleId, 1)}};
  b.insts = {keys};
  b.presets = {Preset{"Keys", 0, 0, {sf2t::Zone{}.g(Reverb, 200).g(Chorus, 100).g(Instrument, 0)}},
               Preset{"Keys 2", 1, 0, {sf2t::Zone{}.g(Instrument, 0)}}, Preset{"Kit", 0, 128, {sf2t::Zone{}.g(Instrument, 0)}}};
  writeFile(path, b.build());
}

// The test audio: 2 s of a gliding tone, 16-bit mono WAV at 48 kHz.
void writeWav(const std::string& path) {
  const int n = 96000;
  std::vector<int16_t> s(static_cast<size_t>(n));
  double ph = 0;
  for (int i = 0; i < n; ++i) {
    ph += 2.0 * 3.141592653589793 * (220.0 + 110.0 * i / n) / 48000.0;
    s[static_cast<size_t>(i)] = static_cast<int16_t>(12000.0 * std::sin(ph));
  }
  std::ofstream f(path, std::ios::binary);
  auto u32 = [&f](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&f](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  f.write("RIFF", 4), u32(36 + static_cast<uint32_t>(n) * 2), f.write("WAVEfmt ", 8), u32(16), u16(1), u16(1), u32(48000), u32(96000), u16(2), u16(16);
  f.write("data", 4), u32(static_cast<uint32_t>(n) * 2), f.write(reinterpret_cast<const char*>(s.data()), static_cast<std::streamsize>(s.size() * 2));
}

// The states each type is checked with: the default, every factory preset, and one with every parameter away
// from its default; Envelope Mod also on each engine.
std::vector<std::pair<std::string, PluginState>> statesOf(const Kind& k) {
  std::vector<std::pair<std::string, PluginState>> v;
  const PluginInfo* info = findPlugin(k.type);
  if (!info) return v;
  v.emplace_back("(default)", defaultPluginState(k.type));
  for (size_t i = 0; i < info->presets.size(); ++i) v.emplace_back(info->presets[i].name, presetState(*info, i));
  PluginState aw = defaultPluginState(k.type);
  for (size_t i = 0; i < info->params.size(); ++i) aw.params[i] = awayFrom(info->params[i], static_cast<uint32_t>(i * 7919u + 13u));
  v.emplace_back("(away)", aw);
  if (std::string(k.type) == "gl.envctl") {
    const PluginInfo& in = *info;
    for (size_t i = 0; i < in.params.size(); ++i)
      if (in.params[i].name == "Engine" || in.params[i].name == "Model")
        for (int m = 0; m < 2; ++m) {
          PluginState st = defaultPluginState(k.type);
          st.params[i] = static_cast<float>(m);
          v.emplace_back("(engine " + std::to_string(m) + ")", st);
        }
  }
  for (auto& e : v) attachFiles(e.second);
  return v;
}

}  // namespace

int main(int argc, char** argv) {
  gl::held::offerScribeForDevelopment();  // Scribe is held for 0.8.0: this test checks its engine and editor
  if (argc > 2 && std::strcmp(argv[1], "--hashes") == 0) {
    gFont = std::string(argv[2]) + "/r22.sf2";
    gWav = std::string(argv[2]) + "/r22.wav";
    writeFont(gFont);
    writeWav(gWav);
    for (const Kind& k : kTypes) {
      const PluginInfo* info = findPlugin(k.type);
      if (!info) continue;
      std::printf("%s | params %zu\n", k.type, info->params.size());
      for (auto& [name, st] : statesOf(k)) {
        const Out o = render(k, st, 48000, 256);
        std::printf("%s | %s | %016llx | peak %.6f | ctl %zu\n", k.type, name.c_str(), static_cast<unsigned long long>(hashOf(o)),
                    static_cast<double>(o.peak), o.ctl.size());
      }
    }
    return 0;
  }
  // 1. Every plugin keeps its parameter count; the redrawn editors take the title band and keep their widths.
  struct Pin {
    const char* type;
    size_t params;
    float width;
  };
  const Pin pins[] = {{"gl.patchplayer", 40, 1100}, {"gl.keyctl", 4, 780},     {"gl.cvctl", 24, 860},       {"gl.cvin", 45, 940},   {"gl.envctl", 204, 920},
                      {"gl.scribe", 8, 1100},       {"gl.turntable", 21, 880}, {"gl.turntablefx", 18, 880}, {"gl.scduck", 7, 760}};
  for (const Pin& p : pins) {
    const PluginInfo* info = findPlugin(p.type);
    const std::string n = p.type;
    expect(info != nullptr, (n + ": in the catalogue").c_str());
    if (!info) continue;
    expect(info->params.size() == p.params, (n + ": keeps its " + std::to_string(p.params) + " parameters").c_str());
    expect(info->ownTitleBand, (n + ": the editor draws the title band").c_str());
    expect(info->editorWidth == p.width, (n + ": editor width " + std::to_string(static_cast<int>(p.width))).c_str());
  }
  // 2. Turntable: Smooth 1-4 show as Settle, Momentum, Stiffness, Carry on both types (same place, range, default).
  for (const char* ty : {"gl.turntable", "gl.turntablefx"}) {
    const PluginInfo* info = findPlugin(ty);
    if (!info) continue;
    const char* want[4] = {"Settle", "Momentum", "Stiffness", "Carry"};
    const float defs[4] = {0.5f, 0.908f, 0.999f, 0.4f};
    int found = 0;
    for (size_t i = 0; i < info->params.size(); ++i)
      for (int k = 0; k < 4; ++k)
        if (info->params[i].name == want[k] && info->params[i].min == 0 && info->params[i].max == 1 && std::fabs(info->params[i].def - defs[k]) < 1e-6 &&
            (k == 0 || info->params[i - 1].name == want[k - 1]))
          ++found;
    expect(found == 4, (std::string(ty) + ": the four hand-spring knobs are named, in order, with their ranges and defaults").c_str());
  }
  // 3. Old (short) states normalise to full states with the defaults filled in.
  for (const Kind& k : kTypes) {
    const PluginInfo* info = findPlugin(k.type);
    if (!info) continue;
    PluginState st = defaultPluginState(k.type);
    st.params.resize(st.params.size() / 2);
    normalizePluginState(st);
    bool ok = st.params.size() == info->params.size();
    for (size_t i = info->params.size() / 2; ok && i < info->params.size(); ++i) {
      // the appended engine choice (Envelope Mod) opens an old state on its old engine; a parameter with a legacy
      // default (K-2) takes that one (K-499 b4: Patch Player's effect routes open To mixer)
      float want = static_cast<int>(i) == info->legacyModelParam ? 0.0f : static_cast<float>(info->params[i].def);
      for (const auto& [li, lv] : info->legacyDefaults)
        if (static_cast<size_t>(li) == i) want = lv;
      ok = std::fabs(st.params[i] - want) < 1e-6f;
    }
    expect(ok, (std::string(k.type) + ": a short state normalises with the defaults (an old state keeps its old engine)").c_str());
  }
  // 4. Every state plays finite audio and controller outputs, the same in 64- and 512-frame blocks where the
  //    engine is block-free (instruments: sound after the notes).
  for (const Kind& k : kTypes) {
    for (auto& [name, st] : statesOf(k)) {
      const Out a = render(k, st, 24000, 64);
      const std::string n = std::string(k.type) + " " + name;
      expect(a.finite, (n + ": finite").c_str());
      if (std::string(k.type) == "gl.scduck") {
        const Out b = render(k, st, 24000, 512);
        expect(hashOf(a) == hashOf(b), (n + ": the same in 64- and 512-frame blocks").c_str());
      }
    }
  }
  // 5. The Ducker's drawn law is the engine's: a steady track ducked by the kick key, sample by sample.
  {
    const int total = 48000;
    for (int v = 0; v < 3; ++v) {
      PluginState st = defaultPluginState("gl.scduck");
      using namespace gl::packs::modulation;
      if (v == 1) st.params[SdThreshold] = -12, st.params[SdRatio] = 10, st.params[SdAttack] = 0.02f, st.params[SdRelease] = 0.4f;
      if (v == 2) st.params[SdThreshold] = -36, st.params[SdRatio] = 2, st.params[SdDepth] = 9, st.params[SdRelease] = 0.05f;
      std::vector<double> key(static_cast<size_t>(total)), gr(static_cast<size_t>(total));
      std::vector<float> kf(static_cast<size_t>(total)), L(static_cast<size_t>(total), 0.5f), R(static_cast<size_t>(total), 0.5f);
      for (int i = 0; i < total; ++i) kf[static_cast<size_t>(i)] = static_cast<float>(duckgraph::kickKey(i / 48000.0)), key[static_cast<size_t>(i)] = kf[static_cast<size_t>(i)];
      duckgraph::Law law;
      law.threshold = st.params[SdThreshold], law.ratio = st.params[SdRatio], law.range = st.params[SdDepth];
      law.attack = st.params[SdAttack], law.release = st.params[SdRelease];
      duckgraph::reduction(law, key.data(), total, 48000.0, gr.data());
      auto fx = packs::createEffect("gl.scduck");
      ProcessContext ctx;
      ctx.sampleRate = 48000.0;
      ChannelAux aux;
      for (int pos = 0; pos < total; pos += 256) {
        SideIo io;
        io.scL = kf.data() + pos;
        io.scR = kf.data() + pos;
        fx->setSideIo(io);
        fx->processAux(st, aux, ctx, L.data() + pos, R.data() + pos, std::min(256, total - pos));
      }
      double worst = 0, most = 0;
      for (int i = 0; i < total; ++i) {
        const double eng = -20.0 * std::log10(std::max(1e-9, static_cast<double>(L[static_cast<size_t>(i)]) / 0.5));
        worst = std::max(worst, std::fabs(eng - gr[static_cast<size_t>(i)]));
        most = std::max(most, gr[static_cast<size_t>(i)]);
      }
      char nm[160];
      std::snprintf(nm, sizeof nm, "Ducker law %d: the drawn reduction is the engine's within 0.01 dB (worst %.5f dB, deepest %.1f dB)", v, worst, most);
      expect(worst < 0.01 && most > 1.0, nm);
    }
    duckgraph::Law l;
    expect(std::fabs(duckgraph::transfer(l, -40) + 40) < 1e-9 && std::fabs(duckgraph::transfer(l, 0) - (0 - 24 * 0.75)) < 1e-9,
           "Ducker law: the static curve is flat below the threshold and 1:ratio above it");
  }
  return finish();
}
