// Gridline - DCO Synth, the level of older songs. K-481 raised the reference engine's output by 10.14 dB (the volume
// curve is scaled to 1 at the default volume), and with it every song saved by 0.7.9 and every FL import. The scale is
// now a parameter at the end (Output level): new instances and the factory presets have it at 100 %, states saved before
// it and FL imports at the unscaled curve the engine had until 0.7.9.
//
// k079 below is measured from 0.7.9 itself (release build, the same parameter values, the same phrase, the DC taken off
// by the same filter: 0.7.9 had no DC blocker).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/flp/FlpEncode.h"
#include "engine/Generators.h"
#include "packs/Packs.h"
#include "../../src/packs/synths/dco.h"

using namespace gl;
using namespace gl::packs::synths::dco;

namespace {

constexpr int kFrames = 44100, kOff = 24000, kBlockN = 256;
constexpr size_t kOldCount = 174;  // what 0.7.9 saves

struct Ref {
  const char* preset;
  double db;
};
constexpr Ref k079[] = {{"Init", -29.675}, {"Rubber Bass", -29.773}, {"Glass Sync Lead", -26.021}, {"Warm Pad One", -33.221}, {"Smooth Lead", -29.675}};

std::vector<float> play(const PluginState& st) {
  std::vector<float> L(kFrames + kBlockN), R(kFrames + kBlockN);
  auto g = packs::createGenerator(st.type);
  if (!g) return {};
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = 44100;
  ctx.tempo = 120;
  for (int at = 0; at < kFrames; at += kBlockN) {
    if (at == 0) g->noteOn(1, 60, 0.8f, 0);
    if (at == kOff / kBlockN * kBlockN) g->noteOff(1, 0);
    g->process(st, aux, ctx, L.data() + at, R.data() + at, kBlockN);
  }
  return L;
}

// Level in dB without its DC part.
double level(std::vector<float> x) {
  const double a = std::exp(-2 * 3.14159265358979 * 5 / 44100);
  double x1 = 0, y1 = 0, q = 0;
  for (float v : x) {
    const double y = v - x1 + a * y1;
    x1 = v, y1 = y;
    q += y * y;
  }
  return 10 * std::log10(std::max(1e-30, q / static_cast<double>(std::max<size_t>(1, x.size()))));
}

PluginState preset(const char* name) {
  const PluginInfo& info = *findPlugin("gl.dcosynth");
  for (size_t i = 0; i < info.presets.size(); ++i)
    if (info.presets[i].name == name) return presetState(info, i);
  return {};
}

// The state as 0.7.9 saves it: the same values, one parameter fewer.
PluginState saved079(const char* name) {
  PluginState s = preset(name);
  if (s.params.size() > kOldCount) s.params.resize(kOldCount);
  return s;
}

void near(double got, double want, const std::string& what) {
  char b[200];
  std::snprintf(b, sizeof b, "%s: %.2f dB, 0.7.9 %.2f dB (within 0.1)", what.c_str(), got, want);
  expect(std::fabs(got - want) < 0.1, b);
}

void testStates() {
  for (const Ref& r : k079) {
    PluginState s = saved079(r.preset);
    normalizePluginState(s);
    near(level(play(s)), r.db, std::string("a 0.7.9 state, ") + r.preset);
  }
}

// The song file, and the state text a plugin in another program saves: both go through the JSON reader.
void testSong() {
  Document d(makeEmptySong());
  const ObjectId ch = d.addChannel("Old", "gl.dcosynth");
  Song old = d.song();
  old.channel(ch)->plugin = saved079("Init");
  Song back;
  std::string err;
  const bool ok = songFromJson(songToJson(old), back, &err) && back.channel(ch);
  expect(ok, "a song saved by 0.7.9 loads");
  if (!ok) return;
  near(level(play(back.channel(ch)->plugin)), k079[0].db, "a 0.7.9 song");
  Song again;
  const bool twice = songFromJson(songToJson(back), again, &err) && again.channel(ch);
  expect(twice && again.channel(ch)->plugin.params == back.channel(ch)->plugin.params, "saved by this version and loaded again: the same values");
  Song fresh = d.song(), fresh2;
  expect(songFromJson(songToJson(fresh), fresh2, &err) && fresh2.channel(ch)->plugin.params == fresh.channel(ch)->plugin.params,
         "a new instance saved and loaded: the same values");
}

// FL's own states: the encoder writes one, the importer reads it, as an FL song does.
void testImport() {
  for (const char* name : {"Init", "Rubber Bass", "Warm Pad One"}) {
    flp::enc::EncodeContext ec;
    const flp::enc::Result r = flp::enc::encode(preset(name), "", nullptr, ec);
    flp::PluginMapping m;
    const bool ok = r.hasState && flp::enc::decodeState(r.flName, r.state, m, ec) && m.state.type == "gl.dcosynth";
    expect(ok, (std::string("FL state of ") + name + " reads").c_str());
    if (!ok) continue;
    double want = 0;
    for (const Ref& k : k079)
      if (std::strcmp(k.preset, name) == 0) want = k.db;
    near(level(play(m.state)), want, std::string("an FL import, ") + name);
  }
}

// What is new keeps today's level: every factory preset, and the parameter itself.
void testNew() {
  const PluginInfo& info = *findPlugin("gl.dcosynth");
  const PluginState a = defaultPluginState("gl.dcosynth");
  PluginState was = a;
  was.params.resize(kOldCount);
  normalizePluginState(was);
  const double up = level(play(a)) - level(play(was));
  char b[120];
  std::snprintf(b, sizeof b, "a new instance keeps today's level, 10.14 dB over the same state from 0.7.9 (%.3f)", up);
  expect(std::fabs(up - 10.140) < 0.005, b);
  bool presets = info.presets.size() == 48;
  for (size_t i = 0; i < info.presets.size(); ++i) {
    const PluginState s = presetState(info, i);
    presets = presets && s.params.size() == kOldCount + 1 && s.params[kOldCount] == 1.0f;
  }
  expect(presets, "all 48 factory presets play at today's level");
  PluginState classic = saved079("Init");
  classic.params[DcModel] = 0;
  PluginState c1 = classic;
  normalizePluginState(classic);
  c1.params.push_back(1.0f);
  expect(play(classic) == play(c1), "the classic engine does not read the level");
}

}  // namespace

int main() {
  testStates();
  testSong();
  testImport();
  testNew();
  return finish();
}
