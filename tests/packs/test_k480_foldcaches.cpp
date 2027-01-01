// K-480 Q6: what an instrument or effect makes from a file (a wavetable, an analysis, an impulse) is remembered per
// reading of the file, so a song that plays a 5.1 file folded and one that does not never get each other's. Both are
// prepared side by side here, with the other one still alive, and each must sound like the same song with a plain
// stereo file of what it should hear. Silent; no audio device.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include "../Check.h"
#include "core/AudioBuffer.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "core/WavWriter.h"
#include "engine/Export.h"
#include "engine/Generators.h"
#include "engine/Sample.h"
#include "engine/ShuttleKerf.h"
#include "packs/Packs.h"
#include "packs/models/harmor.h"
#include "packs/plasma/plasma.h"
#include "packs/seltmann/seltmann.h"
#include "packs/spacefx/sfx_convolver.h"
#include "packs/spacefx/spacefx.h"
#include "packs/synths/gms.h"

using namespace gl;
namespace fs = std::filesystem;

namespace {

constexpr int kRate = 44100;
constexpr size_t kFrames = kRate / 2;

std::string tmp(const std::string& name) { return (fs::temp_directory_path() / ("gl_k480_caches_" + name)).string(); }

// One note of an instrument whose data is prepared as a song with `foldFiles` prepares it.
std::vector<float> note(const PluginState& st, const std::vector<std::string>& foldFiles, ChannelAux& aux) {
  {
    const SampleCache::FoldScope song(foldFiles);
    packs::prepareAux(st, aux);
  }
  std::vector<float> L(12000), R(12000);
  const auto g = packs::createGenerator(st.type);
  if (!g) return {};
  ProcessContext ctx;
  ctx.sampleRate = kRate;
  ctx.tempo = 120;
  g->noteOn(1, 60, 0.9f, 0);
  for (int at = 0; at < 12000; at += 250) g->process(st, aux, ctx, L.data() + at, R.data() + at, 250);
  for (const float v : R) L.push_back(v);  // (GCC 11.4 takes the insert of a whole range here for an overflow)
  return L;
}

float peak(const std::vector<float>& x) {
  float p = 0;
  for (float v : x) p = std::max(p, std::fabs(v));
  return p;
}

struct Files {
  std::string surround, folded, front;
};

void testInstrument(const Files& f, const std::string& name, const std::function<PluginState(const std::string&)>& with) {
  ChannelAux a, b, c, d, e;  // (all alive to the end, as an open project's program is while another song is exported)
  const std::vector<float> front = note(with(f.front), {}, a), fold = note(with(f.folded), {}, b);
  expect(peak(front) > 1e-3f && front != fold, (name + ": the two readings sound different").c_str());
  const std::vector<float> plain = note(with(f.surround), {}, c);
  const std::vector<float> folded = note(with(f.surround), {f.surround}, d);
  const std::vector<float> again = note(with(f.surround), {}, e);
  expect(plain == front, (name + ": a song that does not fold the file plays its front pair").c_str());
  expect(folded == fold, (name + ": beside it, a song that folds it plays the fold").c_str());
  expect(again == front, (name + ": and the first song still plays the front pair").c_str());
}

void testConvolver(const Files& f) {
  packs::spacefx::setConvolverRateHint(kRate);
  auto ir = [&](const std::string& path, const std::vector<std::string>& foldFiles) {
    PluginState st = defaultPluginState("gl.convolver");
    st.params[static_cast<size_t>(packs::spacefx::CvSource)] = static_cast<float>(packs::spacefx::SrcFile);
    st.data = path;
    const SampleCache::FoldScope song(foldFiles);
    const packs::spacefx::IrView v = packs::spacefx::convolverIr(st);
    return v.ir ? std::make_pair(v.ir->left, v.ir->right.vec()) : std::make_pair(std::vector<float>{}, std::vector<float>{});
  };
  const auto front = ir(f.front, {}), fold = ir(f.folded, {});
  expect(peak(front.first) > 1e-4f && front != fold, "convolver: the two readings make different impulses");
  expect(ir(f.surround, {}) == front, "convolver: a song that does not fold the file uses its front pair");
  expect(ir(f.surround, {f.surround}) == fold, "convolver: beside it, a song that folds it uses the fold");
  expect(ir(f.surround, {}) == front, "convolver: and the first song still uses the front pair");
}

void testAnalysis(const Files& f) {
  namespace sm = packs::seltmann;
  auto done = [&](const std::vector<std::string>& foldFiles) {
    sm::JobPtr j;
    {
      const SampleCache::FoldScope song(foldFiles);
      j = sm::requestAnalysis(f.surround);
    }  // (its own thread works on, whatever this one reads now)
    while (j->state == 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    return j;
  };
  const sm::JobPtr plain = done({}), folded = done({f.surround});
  const SamplePtr front = loadSample(f.front), fold = loadSample(f.folded);
  expect(plain != folded && plain->sample && folded->sample, "analysis: one for each reading");
  if (!plain->sample || !folded->sample || !front || !fold) return;
  expect(plain->sample->right.vec() == front->right.vec(), "analysis: of the front pair for a song that does not fold the file");
  expect(folded->sample->right.vec() == fold->right.vec(), "analysis: of the fold for a song that does");
  expect(done({}) == plain && done({f.surround}) == folded, "analysis: and each is found again");
  sm::forgetAnalysis(f.surround);
  expect(done({}) != plain && done({f.surround}) != folded, "analysis: forgetting a file forgets both");
  sm::waitAnalysisIdle();
}

// Shuttle following a Kerf loop: the hits only the surrounds hold are regions of the folded loop only.
void testShuttleKerf() {
  const std::string path = tmp("kerf51.wav");
  AudioBuffer src(6, kRate * 2);
  auto hit = [&](size_t c, double at) {
    for (size_t i = 0; i < 4000; ++i)
      src.at(c, static_cast<size_t>(at * kRate) + i) = static_cast<float>(0.8 * std::exp(-static_cast<double>(i) / 600.0) * std::sin(0.13 * static_cast<double>(i)));
  };
  for (size_t c : {size_t{0}, size_t{1}}) hit(c, 0.0), hit(c, 1.0);
  for (size_t c : {size_t{2}, size_t{4}, size_t{5}}) hit(c, 0.5), hit(c, 1.5);
  writeWavFile(path, src, kRate, 32);
  PluginState st = defaultPluginState("gl.slicer");
  st.data = path;
  auto starts = [&](const std::vector<std::string>& foldFiles) {
    const SampleCache::FoldScope song(foldFiles);
    return shuttlekerf::kerfLoop(st, 120, 96, true).starts.size();
  };
  expect(starts({}) == 2, "Shuttle on Kerf: the front pair's two hits");
  expect(starts({path}) == 4, "Shuttle on Kerf: beside it, a song that folds the file follows all four");
  expect(starts({}) == 2, "Shuttle on Kerf: and the first song still follows two");
  // (both readings are loaded now: nothing else tells the remembered loops apart)
  expect(starts({path}) == 4 && starts({}) == 2, "Shuttle on Kerf: and each keeps its own from then on");
  fs::remove(path);
}

}  // namespace

int main() {
  const Files f{tmp("s51.wav"), tmp("folded.wav"), tmp("front.wav")};
  AudioBuffer src(6, kFrames), front(2, kFrames);
  for (size_t i = 0; i < kFrames; ++i)
    for (int c = 0; c < 6; ++c)
      src.at(static_cast<size_t>(c), i) = static_cast<float>(0.2 * std::sin(6.283185307179586 * (200.0 + 150.0 * c) * static_cast<double>(i) / kRate) +
                                                             0.1 * std::sin(6.283185307179586 * 2.0 * (c + 1) * static_cast<double>(i) / kRate));  // (heard when the file is one cycle)
  std::copy(src.data.begin(), src.data.begin() + 2 * kFrames, front.data.begin());
  writeWavFile(f.surround, src, kRate, 32);
  writeWavFile(f.folded, foldForFormat(src, ExportFormat::Mp3), kRate, 32);
  writeWavFile(f.front, front, kRate, 32);

  testInstrument(f, "Hybrid Synth, wave file", [](const std::string& path) {
    namespace gms = packs::synths::gms;
    PluginState s = defaultPluginState("gl.gms");
    s.params[static_cast<size_t>(gms::osc(0, gms::OsWave))] = static_cast<float>(gms::WvFile);
    gms::WaveFiles w;
    w.path[0] = path;
    s.data = gms::serializeWaveFiles(w);
    return s;
  });
  testInstrument(f, "Halftone, image from audio", [](const std::string& path) {
    PluginState s = defaultPluginState("gl.harmor");
    packs::models::hm::PatchData d;
    d.part[0].image.source = path;
    s.data = packs::models::hm::serializePatch(d);
    return s;
  });
  testInstrument(f, "Plasma, sample oscillator", [](const std::string& path) {
    namespace pl = packs::plasma;
    PluginState s = defaultPluginState("gl.plasma");
    pl::Model m;
    m.osc[0].sample = path;
    s.params[static_cast<size_t>(pl::oscP(0, pl::O_Enable))] = 1;
    s.params[static_cast<size_t>(pl::oscP(0, pl::O_Type))] = static_cast<float>(pl::OscSample);
    s.data = pl::modelToData(m);
    return s;
  });
  testInstrument(f, "Tracker instrument", [](const std::string& path) {
    PluginState s = defaultPluginState("gl.tracker");
    s.data = path;
    return s;
  });
  testConvolver(f);
  testAnalysis(f);
  testShuttleKerf();
  for (const std::string& p : {f.surround, f.folded, f.front}) fs::remove(p);
  return finish();
}
