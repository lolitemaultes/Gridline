// Gridline - K-584: the sound device changes its rate and block size while a song plays through the engine, as the app
// does it: the engine takes the new rate, the program built for the old one plays on for some blocks, then the one built
// for the new rate takes over. Every built-in effect stands inside a Junction and on a mixer track beside an unprocessed
// path (delay compensation), every built-in instrument inside a Junction; the song uses the strip EQ, sends before and
// after the fader, a sidechain, stage distance and focus and a manual latency. Nothing is written outside a buffer and
// the output stays finite.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Song.h"
#include "../../src/engine/AudioEngine.h"
#include "../../src/engine/Program.h"
#include "../../src/packs/modulation/junction.h"
#include "../Check.h"
#include "../GuardedNew.h"
#include "../fixtures/TestSong.h"

using namespace gl;
namespace md = gl::packs::modulation;

namespace {

md::JLink audio(uint32_t s, uint32_t d, float gain = 1, int dp = 0) {
  md::JLink l;
  l.src = s, l.dst = d, l.gain = gain, l.dp = dp;
  return l;
}

// The input through the effect and beside it, with a feedback cable round it.
PluginState junctionFx(const PluginState& inner) {
  md::JGraph g;
  const uint32_t a = md::jAddNode(g, inner, 200, 100), b = md::jAddNode(g, defaultPluginState("gl.delay"), 400, 100);
  md::jConnect(g, audio(md::kJInputs, a), true), md::jConnect(g, audio(a, b), true);
  md::jConnect(g, audio(b, a, 0.2f), true);
  md::jConnect(g, audio(b, md::kJOutputs, 0.5f), true), md::jConnect(g, audio(md::kJInputs, md::kJOutputs, 0.5f), true);
  PluginState st = defaultPluginState("gl.patcherfx");
  st.data = md::serializeJunction(g);
  return st;
}
PluginState junctionSynth(const PluginState& inner) {
  md::JGraph g;
  const uint32_t a = md::jAddNode(g, inner, 200, 100), r = md::jAddNode(g, defaultPluginState("gl.reverb"), 400, 100);
  md::JLink n;
  n.kind = md::JKind::Notes, n.src = md::kJInputs, n.dst = a;
  md::jConnect(g, n, false), md::jConnect(g, audio(a, r), false), md::jConnect(g, audio(r, md::kJOutputs), false);
  PluginState st = defaultPluginState("gl.patcher");
  st.data = md::serializeJunction(g);
  return st;
}

Song songWith(const PluginInfo& info) {
  Song s = makeTestSong();
  s.stage.roomType = 1;  // (distance and focus are heard)
  PluginState st = defaultPluginState(info.type);
  if (info.usesSample && st.data.empty()) st.data = "builtin:snare";
  if (info.kind == PluginKind::Generator) {
    for (Channel& c : s.channels) c.plugin = junctionSynth(st);
  } else if (s.mixer.size() > 3) {
    MixerTrack &a = s.mixer[1], &b = s.mixer[2], &c = s.mixer[3];
    a.slots[0].plugin = junctionFx(st);
    b.slots[0].plugin = st;
    b.slots[0].mix = 0.6f;
    a.eqGain = {4, -5, 6}, b.eqGain = {0, 9, 12};
    a.depth = 0.7f, b.focus = 0.8f, c.latencyOffset = 700;
    a.stereoSep = 0.5f, b.stereoSep = -0.5f;
    Send pre;
    pre.to = c.id, pre.level = 0.4f, pre.preFader = true;
    a.sends.push_back(pre);
    pre.preFader = false, pre.sidechain = true;
    b.sends.push_back(pre);
    c.slots[0].plugin = defaultPluginState("gl.compressor");
    s.mixer[0].slots[0].plugin = defaultPluginState("gl.limiter");
  }
  return s;
}

// One at a time, as the app builds on its interface thread only (a Junction takes its rate from there).
std::shared_ptr<const Program> build(ProgramBuilder& pb, const Song& song) {
  static std::mutex m;
  std::lock_guard<std::mutex> lk(m);
  return pb.build(song);
}

struct Found {
  long damaged = 0;
  bool finite = true, sound = true;
  double at = 0;
  int block = 0;
};

Found run(const PluginInfo& info) {
  Found f;
  const long before = tDamaged;
  {
    const Song song = songWith(info);
    struct Device {
      double rate;
      int block;
    };
    ProgramBuilder pb;
    const auto engine = std::make_unique<AudioEngine>(192000);  // (not on the stack: a Mac's threads have 512 KB)
    AudioEngine& eng = *engine;
    std::vector<float> L(1024), R(1024);
    bool first = true;
    for (const Device d : {Device{192000, 480}, {44100, 256}, {96000, 1024}, {16000, 160}, {48000, 512}, {22050, 333}, {44100, 480}}) {
      eng.setSampleRate(d.rate);
      const int blocks = static_cast<int>((first ? 0.5 : 0.15) * d.rate / d.block) + 4;  // (first: the latency before anything is heard)
      if (first) pb.setSampleRate(d.rate), eng.setProgram(build(pb, song)), eng.setMode(PlayMode::Song), eng.play();
      float peak = 0;
      for (int k = 0; k < blocks; ++k) {
        if (k == 3 && !first) pb.setSampleRate(d.rate), eng.setProgram(build(pb, song));
        eng.process(L.data(), R.data(), d.block);
        for (int i = 0; i < d.block; ++i) {
          const float l = L[static_cast<size_t>(i)], r = R[static_cast<size_t>(i)];
          if (f.finite && !(std::isfinite(l) && std::isfinite(r))) f.finite = false, f.at = d.rate, f.block = k;
          peak = std::max({peak, std::fabs(l), std::fabs(r)});
        }
      }
      first = false;
      if (std::getenv("GL_RATE_TYPE")) std::printf("# %.0f Hz: peak %.4f\n", d.rate, static_cast<double>(peak));
      f.sound = f.sound && peak > 1e-4f;
    }
  }
  f.damaged = tDamaged - before;
  return f;
}

}  // namespace

int main() {
  struct Job {
    const PluginInfo* info;
    Found found;
  };
  std::vector<Job> jobs;
  const char* only = std::getenv("GL_RATE_TYPE");  // debugging aid
  for (const PluginInfo& info : pluginCatalog())
    if (info.kind != PluginKind::NoteFx && !isHostedType(info.type) && (!only || info.type == only)) jobs.push_back({&info, {}});
  std::atomic<size_t> next{0};
  std::vector<std::thread> ts;
  for (unsigned k = 0; k < std::min(4u, std::max(1u, std::thread::hardware_concurrency())); ++k)
    ts.emplace_back([&] {
      for (size_t i; (i = next.fetch_add(1)) < jobs.size();) jobs[i].found = run(*jobs[i].info);
    });
  for (std::thread& t : ts) t.join();
  std::set<std::string> bad, wild, mute;
  for (const Job& j : jobs) {
    const std::string& name = j.info->type;
    if (j.found.damaged) bad.insert(name), std::printf("# %s: %ld blocks of memory written past their ends\n", name.c_str(), j.found.damaged);
    if (!j.found.finite) wild.insert(name), std::printf("# %s: output not finite, first at %.0f Hz, block %d\n", name.c_str(), j.found.at, j.found.block);
    if (!j.found.sound && j.info->kind == PluginKind::Effect) mute.insert(name), std::printf("# %s: silent at a rate\n", name.c_str());
  }
  std::printf("# %zu songs through seven rates\n", jobs.size());
  expect(!jobs.empty() && (only || jobs.size() > 150), "every built-in instrument and effect");
  expect(bad.empty(), "in a Junction and on the mixer: no write outside a buffer, whatever the device's rate changes to");
  expect(wild.empty(), "... and the output stays finite");
  expect(mute.empty(), "... and the song is heard at every rate");
  expect(gDamaged.load() == 0, "... nor a write in what they share");
  return finish();
}
