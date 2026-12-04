// Gridline - the Kick and Snare editors draw their pictures with the instruments' own maths
// (engine/DrumModels.h). A hit computed with the shared functions must equal what the instrument
// plays, and the editors must use those functions, so a picture cannot drift from the sound.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "Check.h"
#include "core/PluginInfo.h"
#include "core/PluginParams.h"
#include "engine/DrumModels.h"
#include "engine/Generators.h"

using namespace gl;
using namespace gl::pp;

namespace {

constexpr double kSr = 24000.0;
constexpr int kN = 6000;

PluginState defaults(const char* type) {
  PluginState st;
  st.type = type;
  for (const ParamDesc& d : findPlugin(type)->params) st.params.push_back(static_cast<float>(d.def));
  return st;
}

std::vector<float> play(const PluginState& st) {
  auto g = createGenerator(st.type);
  ChannelAux aux;
  ProcessContext ctx;
  ctx.sampleRate = kSr;
  std::vector<float> L(kN), R(kN);
  g->noteOn(1, 60, 1.0f, 0);
  g->process(st, aux, ctx, L.data(), R.data(), kN);
  return L;
}

// The voice's noise as the instrument seeds it for note id 1 (two values go to its variation).
dsp::Noise voiceNoise() {
  dsp::Noise n;
  n.seed(1u * 747796405u + 2891336453u);
  n.next();
  n.next();
  return n;
}

// Largest difference after the best single gain (the pan law), relative to the peak.
double fitError(const std::vector<float>& got, const std::vector<double>& want) {
  double num = 0, den = 0, peak = 0;
  for (int i = 0; i < kN; ++i) num += got[i] * want[i], den += want[i] * want[i], peak = std::max(peak, std::fabs(want[i]));
  const double g = den > 0 ? num / den : 0;
  double err = 0;
  for (int i = 0; i < kN; ++i) err = std::max(err, std::fabs(got[i] - g * want[i]));
  return peak > 0 ? err / peak : 1.0;
}

std::string readText(const char* path) {
  std::ifstream in(path);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

int main() {
  // Kick with its click, sub, noise and drive on (variation and key tracking off: the picture has neither).
  for (int curve = 0; curve < 2; ++curve) {
    PluginState st = defaults("gl.kick");
    st.params[KickVariation] = 0, st.params[KickKeyTrack] = 0, st.params[KickVolume] = 1;
    st.params[KickSub] = 0.4f, st.params[KickNoise] = 0.3f, st.params[KickDrive] = 0.5f, st.params[KickTone] = 6000;
    st.params[KickAttack] = 0.002f, st.params[KickSweepCurve] = static_cast<float>(curve);
    const std::vector<float> got = play(st);
    drummodel::KickParams k;
    k.p0 = st.params[KickPitch], k.p1 = st.params[KickEndPitch], k.sweep = st.params[KickSweep], k.decay = st.params[KickDecay];
    k.click = st.params[KickClick], k.drive = st.params[KickDrive], k.sub = st.params[KickSub];
    k.clickTone = st.params[KickClickTone], k.clickLen = st.params[KickClickLen], k.attack = st.params[KickAttack];
    k.tone = st.params[KickTone], k.noiseLvl = st.params[KickNoise], k.noiseDec = st.params[KickNoiseDecay];
    k.linear = curve == 1;
    drummodel::KickState v;
    drummodel::kickStart(v, k, kSr);
    dsp::Noise nz = voiceNoise();
    std::vector<double> want(kN);
    for (int i = 0; i < kN; ++i) {
      want[i] = drummodel::kickStep(v, k, 1.0 / kSr, k.p0, k.sweep, 1.0, nz.next()).out;
      v.t += 1.0 / kSr;
    }
    const double e = fitError(got, want);
    std::printf("# kick curve %d: error %.3g of the peak\n", curve, e);
    expect(e < 1e-5, curve ? "Kick (linear sweep): the shared maths is what the instrument plays" : "Kick: the shared maths is what the instrument plays");
  }
  // Snare with its harmonics, sweep and narrowed wires (ring, click and tilt are after the picture).
  {
    PluginState st = defaults("gl.snare");
    st.params[SnVolume] = 1, st.params[SnRing] = 0, st.params[SnClick] = 0, st.params[SnTilt] = 0, st.params[SnVelTone] = 0;
    st.params[SnHarmonics] = 0.3f, st.params[SnSweep] = 7, st.params[SnNoiseWidth] = 0.5f;
    const std::vector<float> got = play(st);
    drummodel::SnareParams k;
    k.tone = st.params[SnTone], k.snappy = st.params[SnSnappy], k.body = st.params[SnDecay], k.ndec = st.params[SnNoiseDecay];
    k.tuneHz = st.params[SnTune], k.sweep = st.params[SnSweep], k.sweepT = st.params[SnSweepTime];
    k.band = st.params[SnNoiseBand], k.width = st.params[SnNoiseWidth], k.harm = st.params[SnHarmonics];
    drummodel::SnareState v;
    drummodel::snareStart(v, k, kSr, drummodel::snareVelToneFactor(0.0, 1.0));
    dsp::Noise nz = voiceNoise();
    std::vector<double> want(kN);
    for (int i = 0; i < kN; ++i) {
      const drummodel::SnareParts p = drummodel::snareStep(v, k, 1.0 / kSr, 1.0, nz.next());
      want[i] = p.body + p.wire;
      v.t += 1.0 / kSr;
    }
    const double e = fitError(got, want);
    std::printf("# snare: error %.3g of the peak\n", e);
    expect(e < 1e-5, "Snare: the shared maths is what the instrument plays");
  }
  // The editors draw with it.
  const std::string ui = readText("src/app/PluginEditorsFlSynth.cpp");
  expect(ui.find("drummodel::kickStep(") != std::string::npos && ui.find("drummodel::snareStep(") != std::string::npos,
         "the Kick and Snare pictures are computed by the shared step functions");
  expect(ui.find("drummodel::kickPitchAt") != std::string::npos && ui.find("drummodel::kickAmpAt") != std::string::npos &&
             ui.find("drummodel::kickShape") != std::string::npos && ui.find("drummodel::snareBodyEnv") != std::string::npos,
         "the curves (pitch, level, drive, envelopes) use the shared functions");
  const std::string gen = readText("src/engine/Generators.cpp");
  expect(gen.find("drummodel::kickStep(") != std::string::npos && gen.find("drummodel::snareStep(") != std::string::npos,
         "the instruments play through the same functions");
  return finish();
}
