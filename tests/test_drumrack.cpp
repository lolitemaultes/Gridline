// Gridline - Drum Rack child instruments: loading a generator on a pad must
// rebuild that pad's child (not leave the empty sampler in place), so pad
// clicks and typing-keyboard notes sound.
#include <algorithm>
#include <cmath>
#include <string>
#include <vector>
#include "Check.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "engine/Generators.h"
#include "engine/AudioEngine.h"
#include "engine/Program.h"
#include "core/Song.h"
#include "host/HostedPlugins.h"
#include "host/PluginScan.h"

using namespace gl;
using namespace gl::pp;

namespace {

std::string esc(const std::string& in) {
  std::string out;
  for (char c : in) {
    if (c == '%') out += "%25";
    else if (c == '\n') out += "%0A";
    else if (c == '\r') out += "%0D";
    else if (c == '\t') out += "%09";
    else out += c;
  }
  return out;
}

// One P line as PluginEditorsInstrDrumRack writes it: type, data, ins, params,
// then four empty legacy FX fields.
std::string padLine(int idx, const PluginState& child) {
  std::string line = "DR1\nP\t" + std::to_string(idx) + "\t" + child.type + "\t" + esc(child.data) + "\t" + esc(child.ins) + "\t";
  for (size_t i = 0; i < child.params.size(); ++i) {
    if (i) line += ' ';
    line += std::to_string(child.params[i]);
  }
  line += "\t\t\t\t\n";
  return line;
}

float playRms(const PluginState& rack, int note, std::vector<float>& L) {
  auto g = createGenerator("gl.drumrack");
  if (!g) return 0.0f;
  const double sr = 48000.0;
  g->prepareHost(rack, sr);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = sr;
  const int n = 4096;
  L.assign(static_cast<size_t>(n), 0.0f);
  std::vector<float> R(static_cast<size_t>(n), 0.0f);
  g->noteOn(1, note, 1.0f, 0);
  g->process(rack, aux, ctx, L.data(), R.data(), n);
  double s = 0.0;
  for (float x : L) s += static_cast<double>(x) * static_cast<double>(x);
  return static_cast<float>(std::sqrt(s / static_cast<double>(n)));
}

}  // namespace

int main() {
  const double sr = 48000.0;
  // The child instrument itself plays the default typing-keyboard note (48).
  {
    auto g = createGenerator("gl.synth");
    expect(g != nullptr, "gl.synth generator creates");
    if (g) {
      const PluginState st = defaultPluginState("gl.synth");
      ChannelAux aux;
      ProcessContext ctx;
      ctx.sampleRate = sr;
      std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
      g->noteOn(1, 48, 1.0f, 0);
      g->process(st, aux, ctx, L.data(), R.data(), static_cast<int>(L.size()));
      double s = 0.0;
      for (float x : L) s += static_cast<double>(x) * static_cast<double>(x);
      expect(s > 1e-6, "gl.synth sounds at MIDI note 48");
    }
  }

  // Empty rack (sampler children) switched to a synth on pad 0, then played
  // through the rack's own note path.
  {
    PluginState rack = defaultPluginState("gl.drumrack");
    rack.data = padLine(0, defaultPluginState("gl.synth"));
    std::vector<float> L;
    const float r = playRms(rack, 48, L);
    std::printf("# drumrack pad0 gl.synth rms %.6g\n", r);
    expect(r > 1e-4f, "drum rack pad with a loaded instrument sounds on its note (click / typing keyboard)");
  }

  // Starting from the default empty rack and reloading a changed state also
  // swaps the pad's child (the editor edits the state again after creation).
  {
    PluginState rack = defaultPluginState("gl.drumrack");
    auto g = createGenerator("gl.drumrack");
    expect(g != nullptr, "gl.drumrack generator creates");
    if (g) {
      ChannelAux aux;
      ProcessContext ctx;
      ctx.sampleRate = sr;
      g->prepareHost(rack, sr);
      std::vector<float> L(256, 0.0f), R(256, 0.0f);
      g->process(rack, aux, ctx, L.data(), R.data(), static_cast<int>(L.size()));

      rack.data = padLine(0, defaultPluginState("gl.synth"));
      g->prepareHost(rack, sr);
      L.assign(4096, 0.0f);
      R.assign(4096, 0.0f);
      g->noteOn(1, 48, 1.0f, 0);
      g->process(rack, aux, ctx, L.data(), R.data(), static_cast<int>(L.size()));
      double s = 0.0;
      for (float x : L) s += static_cast<double>(x) * static_cast<double>(x);
      const float r = static_cast<float>(std::sqrt(s / static_cast<double>(L.size())));
      std::printf("# drumrack reloaded pad0 gl.synth rms %.6g\n", r);
      expect(r > 1e-4f, "drum rack rebuilds a pad child when its instrument changes");
    }
  }



  // Hosted instrument (third-party plugin) loaded on a pad.
  {
    host::ScanResult r = host::findFormat("clap")->scanInProcess(GRIDLINE_CLAP_TESTPLUG);
    expect(r.ok && !r.classes.empty(), "test CLAP plugin scans");
    host::registerScanResult(r);
    const std::string kClapSynth = "clap:org.gridline.test.synth";
    PluginState child = defaultPluginState(kClapSynth);
    PluginState rack = defaultPluginState("gl.drumrack");
    rack.data = padLine(0, child);
    std::vector<float> L;
    const float rv = playRms(rack, 48, L);
    std::printf("# drumrack pad0 CLAP synth rms %.6g\n", rv);
    expect(rv > 1e-4f, "drum rack pad with a hosted plugin sounds");
  }

  // Full app path: ProgramBuilder + AudioEngine live note (as the pad click and
  // MIDI/typing keyboard send it).
  {
    Song s;
    Pattern p;
    p.id = s.allocateId();
    p.bars = 1;
    s.patterns.push_back(p);
    Channel c;
    c.id = s.allocateId();
    c.name = "Drum Rack";
    c.plugin = defaultPluginState("gl.drumrack");
    c.plugin.data = padLine(0, defaultPluginState("gl.synth"));
    c.mixerTrack = s.masterId();
    s.channels.push_back(c);
    ProgramBuilder b;
    AudioEngine eng(sr);
    auto prog = b.build(s);
    expect(prog && !prog->channels.empty() && prog->channels[0].rt && prog->channels[0].rt->gen, "program builds drum rack channel");
    eng.setProgram(prog);
    eng.noteOn(c.id, 48, 0.9f);
    std::vector<float> L(4096, 0.0f), R(4096, 0.0f);
    eng.process(L.data(), R.data(), 4096);
    double e = 0.0;
    for (float x : L) e += static_cast<double>(x) * static_cast<double>(x);
    const float r = static_cast<float>(std::sqrt(e / static_cast<double>(L.size())));
    std::printf("# engine live note drumrack rms %.6g\n", r);
    expect(r > 1e-4f, "live note through AudioEngine plays drum rack pad");
  }

  return finish();
}
