// Gridline — note processors: event dumps of every factory preset (and a few more states) of the eight
// note processors over fixed test phrases, at two block sizes, hashed and compared with the hashes the
// engine produced before the round-22 editors and the Note Script 2 engine (captured from main). An editor
// change must never change what a processor plays: any difference fails here, note for note.
//   NOTEFX_DUMP_DIR=<dir>  writes each case's events as text (one line per event) for a diff.
//   NOTEFX_DUMP_PRINT=1    prints the hash table in source form (to refresh it on purpose).
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/PluginInfo.h"
#include "engine/NoteFx.h"
#include "packs/modulation/modulation.h"

using namespace gl;
namespace mod = gl::packs::modulation;

namespace {

struct Ev {
  int64_t at;
  NoteMsg m;
};

Ev on(int64_t at, uint32_t id, float pitch, float vel = 0.8f, int16_t color = 0) {
  NoteMsg m;
  m.kind = NoteMsg::On;
  m.id = id;
  m.pitch = pitch;
  m.velocity = vel;
  m.color = color;
  return {at, m};
}
Ev off(int64_t at, uint32_t id) {
  NoteMsg m;
  m.kind = NoteMsg::Off;
  m.id = id;
  return {at, m};
}
Ev allOff(int64_t at) {
  NoteMsg m;
  m.kind = NoteMsg::AllOff;
  return {at, m};
}

std::vector<Ev> run(const PluginState& st, const NoteFxAux& aux, const std::vector<Ev>& inputs, int64_t total, int block) {
  auto fx = createNoteFx(st.type);
  std::vector<Ev> out;
  if (!fx) return out;
  uint32_t ids = 1;
  NoteBuffer in, res;
  constexpr double sr = 44100, tempo = 120;
  constexpr int ppq = 96;
  for (int64_t pos = 0; pos < total; pos += block) {
    const int n = static_cast<int>(std::min<int64_t>(block, total - pos));
    in.clear();
    res.clear();
    for (const auto& e : inputs)
      if (e.at >= pos && e.at < pos + n) {
        NoteMsg m = e.m;
        m.offset = static_cast<int>(e.at - pos);
        in.push(m);
      }
    in.sort();
    NoteFxContext ctx;
    ctx.sampleRate = sr;
    ctx.tempo = tempo;
    ctx.ppq = ppq;
    ctx.from = 0;
    ctx.len = n;
    ctx.anchorTick = 0;
    ctx.clock = pos;
    ctx.spt = sr * 60.0 / (tempo * ppq);
    ctx.playing = true;
    ctx.idCounter = &ids;
    fx->process(st, aux, ctx, in, res);
    for (int i = 0; i < res.count; ++i) out.push_back({pos + res.ev[i].offset, res.ev[i]});
  }
  return out;
}

// The test phrases (absolute sample positions at 44.1 kHz, 120 BPM: a sixteenth is 5512.5 samples).
struct Phrase {
  const char* name;
  std::vector<Ev> ev;
  int64_t total;
};
std::vector<Phrase> phrases() {
  std::vector<Phrase> v;
  v.push_back({"triad", {on(0, 1, 60), on(0, 2, 64, 0.6f), on(0, 3, 67, 0.9f), off(88200, 2), off(88200, 1), off(88200, 3)}, 100000});
  {
    Phrase p{"melody", {}, 140000};
    const float pitches[8] = {60, 62, 64, 65, 67, 69, 71, 72};
    for (int i = 0; i < 8; ++i) {
      const int64_t t = 1000 + i * 15000;
      p.ev.push_back(on(t, 10 + static_cast<uint32_t>(i), pitches[i], 0.3f + 0.09f * static_cast<float>(i), static_cast<int16_t>(i * 2)));
      p.ev.push_back(off(t + 16000, 10 + static_cast<uint32_t>(i)));  // legato overlap
    }
    v.push_back(p);
  }
  v.push_back({"chords",
               {on(300, 21, 48, 0.5f, 1), on(300, 22, 55, 0.7f, 3), on(30000, 23, 63, 1.0f, 7), off(45000, 21), on(46000, 24, 70, 0.2f, 12),
                off(60000, 22), off(61000, 23), allOff(70000), on(72000, 25, 36.5f, 0.66f, 15), off(90000, 25), off(90001, 24)},
               100000});
  {
    Phrase p{"sweep", {}, 140000};
    for (int i = 0; i < 32; ++i) {
      const int64_t t = 200 + i * 4000;
      p.ev.push_back(on(t, 40 + static_cast<uint32_t>(i), static_cast<float>(i * 4), static_cast<float>(i) / 31.0f, static_cast<int16_t>(i % 16)));
      p.ev.push_back(off(t + 3000, 40 + static_cast<uint32_t>(i)));
    }
    v.push_back(p);
  }
  return v;
}

uint64_t fnv(const std::string& s, uint64_t h = 1469598103934665603ull) {
  for (unsigned char c : s) h = (h ^ c) * 1099511628211ull;
  return h;
}

std::string dump(const std::vector<Ev>& ev) {
  std::string s;
  char b[256];
  for (const auto& e : ev) {
    const NoteMsg& m = e.m;
    std::snprintf(b, sizeof b, "%" PRId64 " %d id %08x p %.6f v %.6f c %d t %d pan %.4f rel %.4f mx %.4f my %.4f det %.4f\n", e.at,
                  static_cast<int>(m.kind), m.id, static_cast<double>(m.pitch), static_cast<double>(m.velocity), m.color, m.target,
                  static_cast<double>(m.pan), static_cast<double>(m.release), static_cast<double>(m.modX), static_cast<double>(m.modY),
                  static_cast<double>(m.detune));
    s += b;
  }
  return s;
}

struct Case {
  std::string name;
  PluginState st;
};

PluginState with(PluginState s, std::initializer_list<std::pair<int, float>> kv) {
  for (const auto& [k, v] : kv)
    if (static_cast<size_t>(k) < s.params.size()) s.params[static_cast<size_t>(k)] = v;
  return s;
}

std::vector<Case> cases() {
  std::vector<Case> v;
  for (const char* type : {"gl.arp", "gl.chord", "gl.notesq", "gl.keymap", "gl.split", "gl.velscale", "gl.colormap", "gl.notescript"}) {
    const PluginInfo* info = findPlugin(type);
    if (!info) continue;
    for (size_t p = 0; p < info->presets.size(); ++p) v.push_back({std::string(type) + "/" + info->presets[p].name, presetState(*info, p)});
  }
  const PluginState arp = defaultPluginState("gl.arp");
  for (int d = 0; d < 7; ++d)
    v.push_back({"gl.arp/dir" + std::to_string(d), with(arp, {{mod::ArDirection, static_cast<float>(d)}, {mod::ArRange, 1}, {mod::ArSwing, 0.4f},
                                                               {mod::ArRepeat, 2}, {mod::ArVelMode, static_cast<float>(d % 3)}, {mod::ArTranspose, 3}})});
  v.push_back({"gl.arp/latch", with(arp, {{mod::ArLatch, 1}, {mod::ArRate, 7}, {mod::ArGate, 1.0f}})});
  const PluginState ch = defaultPluginState("gl.chord");
  for (int t = 0; t < 18; t += 3)
    v.push_back({"gl.chord/t" + std::to_string(t), with(ch, {{mod::ChType, static_cast<float>(t)}, {mod::ChInversion, static_cast<float>(t % 4)},
                                                            {mod::ChSpread, static_cast<float>(t % 4)}, {mod::ChStrum, 0.02f}, {mod::ChStrumDir, static_cast<float>(t % 3)},
                                                            {mod::ChVelSpread, 0.5f}, {mod::ChBass, static_cast<float>(t % 2)}})});
  const PluginState sq = defaultPluginState("gl.notesq");
  v.push_back({"gl.notesq/mixed", with(sq, {{mod::seqParam(2, mod::SqOn), 0}, {mod::seqParam(3, mod::SqTie), 1}, {mod::seqParam(4, mod::SqNote), 9},
                                            {mod::seqParam(5, mod::SqNote), 7}, {mod::seqParam(6, mod::SqOctave), -1}, {mod::SqLength, 7},
                                            {mod::SqSwing, 0.5f}, {mod::SqThru, 1}, {mod::SqVelMode, 1}, {mod::SqTranspose, -5}})});
  const PluginState km = defaultPluginState("gl.keymap");
  for (int sn = 0; sn < 4; ++sn)
    v.push_back({"gl.keymap/snap" + std::to_string(sn), with(km, {{mod::KmRoot, 2}, {mod::KmScale, 3}, {mod::KmSnap, static_cast<float>(sn)},
                                                                 {mod::KmMap + 1, -13}, {mod::KmMap + 4, 2}, {mod::KmTranspose, 5},
                                                                 {mod::KmOctave, -1}, {mod::KmMulti, static_cast<float>(sn % 2)}})});
  const PluginState sp = defaultPluginState("gl.split");
  v.push_back({"gl.split/first", with(sp, {{mod::SpMode, 1}, {mod::splitParam(2, mod::SpOn), 1}, {mod::splitParam(2, mod::SpVelLow), 0.5f},
                                           {mod::splitParam(3, mod::SpOn), 1}, {mod::splitParam(3, mod::SpTranspose), 24}})});
  const PluginState vs = defaultPluginState("gl.velscale");
  v.push_back({"gl.velscale/legacy", with(vs, {{mod::VsCenter, 0.4f}, {mod::VsMultiply, -0.7f}, {mod::VsTension, 0.6f}, {mod::VsHumanize, 0.2f},
                                               {mod::VsHumanMode, 0}, {mod::VsMin, 0.1f}, {mod::VsMax, 0.9f}, {mod::VsOffset, 0.1f}})});
  v.push_back({"gl.velscale/ref", with(vs, {{mod::VsModel, 1}, {mod::vsRef(0, mod::VfMultiply), 0.5f}, {mod::vsRef(0, mod::VfTension), -0.3f},
                                            {mod::vsRef(1, mod::VfOffset), 0.2f}, {mod::vsRef(3, mod::VfHumanize), 0.4f}, {mod::vsRef(3, mod::VfMode), 2},
                                            {mod::vsRef(4, mod::VfMultiply), -1}, {mod::vsRef(2, mod::VfOffset), 0.1f}})});
  const PluginState cm = defaultPluginState("gl.colormap");
  for (int src = 0; src < 4; ++src) {
    PluginState s = with(cm, {{mod::CmSource, static_cast<float>(src)}});
    for (int g = 0; g < 16; ++g) s.params[static_cast<size_t>(mod::CmMap + g)] = static_cast<float>((g * 3 + src) % 10);
    v.push_back({"gl.colormap/src" + std::to_string(src), s});
  }
  // Note Script: today's scripts (the default, the hint's example, the engine test's, the VFX import's shapes).
  const char* scripts[] = {
      "",
      "pitch = pitch\nvelocity = vel\nplay = 1\n",
      "play = rand() < a\n",
      "pitch = pitch + 12 * (a > 0.4)\nvelocity = vel * 0.5\nplay = pitch != 61\n",
      "# Converted from an FL Studio VFX script.\n# note out: note + 12 * (count % 2)\npitch = (pitch + (12 * (n % 2)))\nvelocity = (vel * 0.5)\nplay = (rand() < b)\n",
      "pitch = pitch + floor(beat) % 3\nvelocity = clamp(vel + 0.1 * sin(t * 3), 0, 1)\nplay = color != 5\n",
      "pitch = pitch + 7\nfoo = 3\nvelocity = vel * rand()\n",
      "velocity = (vel + (b * (rand() + rand() + rand() + rand() - 2) * 1.7320508))\npitch = floor(pitch + (c * 4 + 1) * rand())\n",
      "pitch = quant(pitch / 12, 2) * 12 + tri(n / 4) * 5\nvelocity = smoothstep(0, 1, vel) * lerp(0.5, 1, a)\nplay = n % 3 != 2 || vel > 0.7\n",
  };
  const PluginState ns = defaultPluginState("gl.notescript");
  for (size_t i = 0; i < sizeof scripts / sizeof scripts[0]; ++i) {
    PluginState s = with(ns, {{mod::NsA, 0.3f + 0.1f * static_cast<float>(i % 5)}, {mod::NsB, 0.6f}, {mod::NsC, 0.25f}});
    s.data = scripts[i];
    v.push_back({"gl.notescript/s" + std::to_string(i), s});
  }
  {
    PluginState s = with(ns, {{mod::NsEnable, 0}});
    s.data = scripts[3];
    v.push_back({"gl.notescript/disabled", s});
  }
  return v;
}

// Captured from main (d5a70fef) before any round-22 change: case|phrase|block -> hash.
struct Golden {
  const char* key;
  uint64_t hash;
};
#include "notefx_dump_golden.inc"

}  // namespace

int main() {
  const char* dir = std::getenv("NOTEFX_DUMP_DIR");
  const bool print = std::getenv("NOTEFX_DUMP_PRINT") != nullptr;
  NoteFxAux aux;
  for (int i = 0; i < 8; ++i) aux.targets[i] = 3 + i;
  int compared = 0, differ = 0, added = 0;
  for (const Case& c : cases()) {
    NoteFxAux a = aux;
    prepareNoteFxAux(c.st, a);
    for (const Phrase& p : phrases())
      for (int block : {64, 512}) {
        const std::string text = dump(run(c.st, a, p.ev, p.total, block));
        const std::string key = c.name + "|" + p.name + "|" + std::to_string(block);
        const uint64_t h = fnv(text);
        if (print) std::printf("    {\"%s\", 0x%016" PRIx64 "ull},\n", key.c_str(), h);
        if (dir) {
          std::string name = key;
          for (char& ch : name)
            if (ch == '/' || ch == '|' || ch == ' ') ch = '_';
          if (FILE* fp = std::fopen((std::string(dir) + "/" + name + ".txt").c_str(), "wb")) {
            std::fwrite(text.data(), 1, text.size(), fp);
            std::fclose(fp);
          }
        }
        const Golden* g = nullptr;
        for (const Golden& x : kGolden)
          if (key == x.key) g = &x;
        if (!g) {  // a case added since (a new preset): nothing to compare with yet
          ++added;
          std::printf("# new case, no golden hash yet: %s\n", key.c_str());
          continue;
        }
        ++compared;
        if (g->hash != h) {
          ++differ;
          std::printf("# events differ: %s\n", key.c_str());
        }
      }
  }
  const int goldens = static_cast<int>(sizeof kGolden / sizeof kGolden[0]);
  std::printf("# %d cases compared, %d differ, %d new\n", compared, differ, added);
  expect(compared > 300, "event dumps: every case has a golden hash to compare with");
  expect(compared == goldens, "event dumps: every case of the golden table is still played (none is missing)");
  expect(differ == 0, "event dumps: every note processor plays note for note what it played before");
  return finish();
}
