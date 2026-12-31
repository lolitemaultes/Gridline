// Gridline CLI — `gridline bench --mod` (K-476 M0, plan §3.10 / R5): what the modulation layer costs today,
// the baseline every drag-to-modulate slice is measured against.
//   gridline bench --mod [--plugin <GridlineTest.clap>] [--seconds S] [--repeat N] [--json out.json]
// The song is K-474's "light" benchmark song (engine/BenchSongs.h: 8 built-in synths, 8 tracks, 2 effects
// each; pattern mode), so the numbers share one set with K-471/K-474. Variants:
//   links   0, 8, 32 board-LFO links (8 sources of every kind; targets: mixer volume, pan and EQ, the synths'
//           cutoff and resonance, the effects' first knob and mix, and the hosted plugins' level);
//   hosted  none, 4 CLAP test gains in process, the same 4 in their own process (sandbox; needs --plugin);
//   buffer  128, 256, 512 frames at 48 kHz.
// Every point is a fresh program and engine rendering S seconds as fast as it can (not paced): the median
// time per buffer of N runs, against the buffer's deadline. "+links" is the time over the same song with
// no links. UI thread: building the program, lfoLinksOn (the per-knob query today: a scan) and
// ProgramBuilder::lfoValue (the knob's live value) at 0..200 links, in nanoseconds a call.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "core/Document.h"
#include "core/Lfo.h"
#include "core/Params.h"
#include "core/PluginParams.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/BenchSongs.h"
#include "engine/Program.h"
#include "host/HostedPlugins.h"
#include "host/PluginPrefs.h"
#include "host/PluginScan.h"

int benchModMain(int argc, char** argv);

namespace {

using namespace gl;
using Clock = std::chrono::steady_clock;

constexpr const char* kGain = "clap:org.gridline.test.gain";
constexpr double kRate = 48000;

double since(Clock::time_point t0) { return std::chrono::duration<double>(Clock::now() - t0).count(); }

double medianOf(std::vector<double> v) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[v.size() / 2];
}

// The targets of the light song a link may take, in a spread order (hosted levels first when present).
std::vector<ParamId> targetsOf(const Song& s, bool hosted) {
  std::vector<ParamId> v;
  std::vector<ObjectId> tracks;
  for (size_t i = 1; i < s.mixer.size(); ++i)
    if (s.mixer[i].id != s.masterId() && s.mixer[i].slots.size() >= 3 && !s.mixer[i].slots[0].plugin.type.empty()) tracks.push_back(s.mixer[i].id);
  if (hosted)
    for (size_t k = 0; k < tracks.size() && k < 4; ++k) v.push_back(slotParam(tracks[k], 2, 0));
  for (int round = 0; round < 6; ++round) {
    for (ObjectId t : tracks) {
      switch (round) {
        case 0: v.push_back(mixerParam(t, MixerParam::Pan)); break;
        case 1: v.push_back(slotParam(t, 0, 0)); break;
        case 2: v.push_back(mixerParam(t, MixerParam::EqMidGain)); break;
        case 3: v.push_back(slotMixParam(t, 1)); break;
        case 4: v.push_back(mixerParam(t, MixerParam::Volume)); break;
        default: break;
      }
    }
    if (round == 5)
      for (const Channel& c : s.channels)
        if (c.plugin.type == "gl.synth") v.push_back(channelPluginParam(c.id, pp::SynCutoff)), v.push_back(channelPluginParam(c.id, pp::SynResonance));
  }
  return v;
}

// `links` board links from 8 sources (every kind, smoothing on some) over the song's targets.
Song withLinks(const Song& base, int links, bool hosted) {
  Document d(base);
  if (links <= 0) return d.song();
  const std::vector<ParamId> targets = targetsOf(d.song(), hosted);
  std::vector<ObjectId> src;
  for (int s = 0; s < 8; ++s) {
    const LfoKind kind = s == 5 ? LfoKind::Chaos : s == 7 ? LfoKind::Random : LfoKind::Lfo;
    SongLfo l = lfo::makeDefault(d.song(), kind);
    l.shape = static_cast<LfoShape>(s % 7);
    l.smoothMs = s % 2 ? 8.0f : 0.0f;
    l.restart = s % 3 ? LfoRestart::Free : LfoRestart::OnPlay;
    src.push_back(d.addLfo(l));
  }
  int made = 0;
  for (size_t k = 0; made < links && k < targets.size() * src.size(); ++k)
    if (lfo::link(d, src[k % src.size()], targets[(k / src.size() + k) % targets.size()], 0.1f)) ++made;
  return d.song();
}

// 4 CLAP test gains on the effect tracks (slot 3), in their own process when `sandbox`.
bool addGains(Song& s, bool sandbox) {
  host::setRunInSandbox(kGain, sandbox);
  int added = 0;
  for (size_t i = 1; i < s.mixer.size() && added < 4; ++i) {
    MixerTrack& t = s.mixer[i];
    if (t.id == s.masterId() || t.slots.size() < 3 || t.slots[0].plugin.type.empty()) continue;
    t.slots[2] = EffectSlot{};
    t.slots[2].plugin = defaultPluginState(kGain);
    ++added;
  }
  return added == 4;
}

// Median microseconds per buffer.
double perBuffer(const Song& s, int frames, double seconds, int repeat) {
  std::vector<double> runs;
  for (int r = 0; r < repeat; ++r) {
    ProgramBuilder pb;
    pb.setSampleRate(kRate);
    pb.setPdc(true);
    AudioEngine eng(kRate);
    eng.setProgram(pb.build(s));
    eng.setLooping(true);
    eng.setMode(PlayMode::Pattern);
    eng.setPattern(s.patterns.empty() ? kNoId : s.patterns[0].id);
    eng.play();
    std::vector<float> l(static_cast<size_t>(frames)), rr(static_cast<size_t>(frames));
    for (int k = 0; k < 40; ++k) eng.process(l.data(), rr.data(), frames);  // warm up (plugins start, voices sound)
    const int n = std::max(1, static_cast<int>(seconds * kRate / frames));
    const auto t0 = Clock::now();
    for (int k = 0; k < n; ++k) eng.process(l.data(), rr.data(), frames);
    runs.push_back(since(t0) * 1e6 / n);
    eng.stop();
  }
  return medianOf(runs);
}

}  // namespace

int benchModMain(int argc, char** argv) {
  int repeat = 3;
  double seconds = 4;
  std::string jsonOut, plugin;
  for (int i = 3; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--repeat") && i + 1 < argc) repeat = std::max(1, std::atoi(argv[++i]));
    else if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = std::max(0.2, std::atof(argv[++i]));
    else if (!std::strcmp(argv[i], "--json") && i + 1 < argc) jsonOut = argv[++i];
    else if (!std::strcmp(argv[i], "--plugin") && i + 1 < argc) plugin = argv[++i];
  }
  Song light;
  std::string err;
  if (!benchsongs::make("light", light, &err)) {
    std::fprintf(stderr, "error: light: %s\n", err.c_str());
    return 1;
  }
  bool haveGain = false;
  if (!plugin.empty()) {
    const host::Format* f = host::findFormat("clap");
    const host::ScanResult r = f ? f->scanInProcess(plugin) : host::ScanResult{};
    if (r.ok) {
      host::registerScanResult(r);
      host::setChildExecutable(host::selfExecutablePath());
      haveGain = true;
    } else {
      std::fprintf(stderr, "warning: cannot load %s: hosted rows skipped\n", plugin.c_str());
    }
  }
  const int links[] = {0, 8, 32};
  const int buffers[] = {128, 256, 512};
  const char* hostedNames[] = {"built-in", "clap x4", "clap x4 sandboxed"};
  std::string json = "{\"mod\": {\"song\": \"light\", \"rate\": 48000, \"seconds\": " + std::to_string(seconds) + ", \"repeat\": " +
                     std::to_string(repeat) + ", \"engine\": [";
  std::printf("K-476 M0 modulation cost: song \"light\" (pattern mode), 48 kHz, %.1f s per run, median of %d, not paced\n", seconds, repeat);
  std::printf("  %-18s %6s %6s %12s %9s %10s\n", "plugins", "buffer", "links", "us/buffer", "% dline", "+links us");
  bool first = true;
  for (int h = 0; h < 3; ++h) {
    if (h > 0 && !haveGain) {
      std::printf("  %-18s (skipped: needs --plugin <GridlineTest.clap>)\n", hostedNames[h]);
      continue;
    }
    Song base = light;
    if (h > 0 && !addGains(base, h == 2)) {
      std::printf("  %-18s (skipped: no 4 tracks to put the test gain on)\n", hostedNames[h]);
      continue;
    }
    for (int frames : buffers) {
      const double deadline = frames / kRate * 1e6;
      double zero = 0;
      for (int n : links) {
        const Song s = withLinks(base, n, h > 0);
        const int made = static_cast<int>(s.modLinks.size());
        const double us = perBuffer(s, frames, seconds, repeat);
        if (n == 0) zero = us;
        std::printf("  %-18s %6d %6d %12.1f %8.2f%% %10.1f\n", hostedNames[h], frames, made, us, us / deadline * 100.0, us - zero);
        char row[320];
        std::snprintf(row, sizeof row, "%s{\"plugins\": \"%s\", \"buffer\": %d, \"links\": %d, \"usPerBuffer\": %.2f, \"deadlinePct\": %.3f, \"addUs\": %.2f}",
                      first ? "" : ", ", hostedNames[h], frames, made, us, us / deadline * 100.0, us - zero);
        json += row;
        first = false;
      }
    }
  }
  host::setRunInSandbox(kGain, false);
  // UI thread: build, per-knob query, live value.
  json += "], \"ui\": [";
  std::printf("  UI thread (built-in song):\n  %6s %10s %12s %12s\n", "links", "build ms", "linksOn ns", "value ns");
  first = true;
  for (int n : {0, 8, 32, 200}) {
    // 200 links need more targets than the light song has: up to 8 sources per target.
    Song s = withLinks(light, std::min(n, 32), false);
    if (n > 32) {
      Document d(s);
      const std::vector<ParamId> t = targetsOf(d.song(), false);
      int made = static_cast<int>(d.song().modLinks.size());
      for (int extra = 0; made < n && extra < 32; ++extra) {
        SongLfo l = lfo::makeDefault(d.song());
        const ObjectId id = d.addLfo(l);
        if (id == kNoId) break;
        for (size_t k = 0; made < n && k < t.size(); ++k)
          if (lfo::link(d, id, t[(k + static_cast<size_t>(extra) * 3) % t.size()], 0.05f)) ++made;
      }
      s = d.song();
    }
    std::vector<double> builds;
    ProgramBuilder pb;
    for (int r = 0; r < std::max(3, repeat); ++r) {
      const auto t0 = Clock::now();
      auto p = pb.build(s);
      builds.push_back(since(t0) * 1e3);
    }
    std::vector<ParamId> knobs = targetsOf(s, false);
    AudioEngine eng(kRate);
    eng.setProgram(pb.build(s));
    std::vector<float> l(64), rr(64);
    for (int k = 0; k < 8; ++k) eng.process(l.data(), rr.data(), 64);
    size_t sink = 0;
    const int kCalls = 50000;
    auto t0 = Clock::now();
    for (int k = 0; k < kCalls; ++k) {
      const ParamId& p = knobs[static_cast<size_t>(k) % knobs.size()];
      sink += lfoLinksOn(s, p.owner, p.index).size();
    }
    const double onNs = since(t0) * 1e9 / kCalls;
    double acc = 0;
    t0 = Clock::now();
    for (int k = 0; k < kCalls; ++k) {
      double v = 0;
      if (pb.lfoValue(knobs[static_cast<size_t>(k) % knobs.size()], v)) acc += v;
    }
    const double valNs = since(t0) * 1e9 / kCalls;
    const int made = static_cast<int>(s.modLinks.size());
    std::printf("  %6d %10.2f %12.0f %12.0f%s\n", made, medianOf(builds), onNs, valNs, sink == 0 && acc == 0 && made ? " (nothing found)" : "");
    char row[200];
    std::snprintf(row, sizeof row, "%s{\"links\": %d, \"buildMs\": %.3f, \"linksOnNs\": %.1f, \"lfoValueNs\": %.1f}", first ? "" : ", ", made,
                  medianOf(builds), onNs, valNs);
    json += row;
    first = false;
  }
  json += "]}}\n";
  if (!jsonOut.empty()) std::ofstream(jsonOut) << json;
  return 0;
}
