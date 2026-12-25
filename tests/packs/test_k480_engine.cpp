// K-480 S2b: surround in the engine. A track placed by a surround layout is panned into its
// destination's bed (the Master, or a surround bus); the Master's bed is what a multichannel device
// and a multichannel render get, and the stereo output is its fold-down. Surround off: nothing changes
// (the S0 goldens; here also off -> on -> off).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "../k480/FakeDevice.h"
#include "../k480/RenderDigest.h"
#include "core/Automation.h"
#include "core/Document.h"
#include "core/Params.h"
#include "core/PatternAutomation.h"
#include "core/Song.h"
#include "core/SurroundOps.h"
#include "engine/AudioEngine.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "engine/Spatial.h"

using namespace gl;
using namespace gl::k480test;

namespace {

constexpr int kRate = 48000;

// The test effect: a steady sine at param 0 Hz (0.25 peak), the same on both sides.
class TestSine final : public Effect {
 public:
  void process(const PluginState& s, const ProcessContext&, float* L, float* R, int n) override {
    const double f = s.params.empty() ? 100.0 : s.params[0];
    for (int i = 0; i < n; ++i, ++t_) L[i] = R[i] = static_cast<float>(0.25 * std::sin(6.283185307179586 * f * static_cast<double>(t_) / kRate));
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
std::unique_ptr<Effect> testFactory(const std::string& type) {
  if (type == "test.sine") return std::make_unique<TestSine>();
  return nullptr;
}

// A song whose insert 1 plays a 300 Hz sine (the test effect), placed at `az` in `layout`.
Song sineSong(SurroundLayout layout, double az, double spread = 0.0) {
  Song s = makeEmptySong();
  s.mixer[1].slots[0].plugin.type = "test.sine";
  s.mixer[1].slots[0].plugin.params = {300.0f, 0.0f};
  s.surround.layout = layout;
  s.mixer[1].az = static_cast<float>(az);
  s.mixer[1].placed = true;
  s.mixer[1].spread = static_cast<float>(spread);
  return s;
}

struct Run {
  std::vector<float> L, R;
  std::vector<std::vector<float>> bed;  // kMaxBed planes
};

Run render(const Song& s, int frames, int threads = 1, int block = 256, PlayMode mode = PlayMode::Pattern, bool launch = false) {
  ProgramBuilder b;
  AudioEngine e(kRate);
  b.setSampleRate(kRate);
  e.setThreads(threads);
  e.setProgram(b.build(s));
  e.setMode(mode);
  if (!s.patterns.empty()) e.setPattern(s.patterns[0].id);
  e.play();
  if (launch) e.launchClip(s.playlist[0].id);
  Run r;
  r.bed.assign(spatial::kMaxBed, {});
  std::vector<float> L(static_cast<size_t>(block)), R(static_cast<size_t>(block));
  std::vector<std::vector<float>> bp(spatial::kMaxBed, std::vector<float>(static_cast<size_t>(block)));
  float* bed[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) bed[c] = bp[static_cast<size_t>(c)].data();
  for (int done = 0; done < frames; done += block) {
    const int n = std::min(block, frames - done);
    e.process(L.data(), R.data(), n, nullptr, bed);
    r.L.insert(r.L.end(), L.begin(), L.begin() + n);
    r.R.insert(r.R.end(), R.begin(), R.begin() + n);
    for (int c = 0; c < spatial::kMaxBed; ++c)
      r.bed[static_cast<size_t>(c)].insert(r.bed[static_cast<size_t>(c)].end(), bp[static_cast<size_t>(c)].begin(), bp[static_cast<size_t>(c)].begin() + n);
  }
  return r;
}

double rms(const std::vector<float>& x, size_t from = 4800) {
  double s = 0;
  size_t c = 0;
  for (size_t i = from; i < x.size(); ++i) s += static_cast<double>(x[i]) * x[i], ++c;
  return c ? std::sqrt(s / static_cast<double>(c)) : 0.0;
}

// Only bed channel `ch` carries the sound (others below -60 dB of it).
bool onlyOn(const Run& r, int ch, int channels) {
  const double main = rms(r.bed[static_cast<size_t>(ch)]);
  if (main < 1e-3) return false;
  for (int c = 0; c < channels; ++c)
    if (c != ch && rms(r.bed[static_cast<size_t>(c)]) > main * 1e-3) return false;
  return true;
}

void testSpeakers() {
  for (SurroundLayout lay : {SurroundLayout::S51, SurroundLayout::S71}) {
    const spatial::Layout sl = lay == SurroundLayout::S51 ? spatial::Layout::S51 : spatial::Layout::S71;
    const int nc = spatial::channels(sl);
    for (int ch = 0; ch < nc; ++ch) {
      double a = 0;
      if (!spatial::speakerAngle(sl, ch, a)) continue;
      const Run r = render(sineSong(lay, a), kRate / 2);
      expect(onlyOn(r, ch, spatial::kMaxBed),
             (std::string(lay == SurroundLayout::S51 ? "5.1" : "7.1") + ": a track at " + spatial::channelName(sl, ch) + "'s angle plays there alone").c_str());
    }
  }
  // Between two speakers: constant power.
  const Run a = render(sineSong(SurroundLayout::S51, 30), kRate / 2), b = render(sineSong(SurroundLayout::S51, 70), kRate / 2);
  auto total = [](const Run& r) {
    double e = 0;
    for (int c = 0; c < 6; ++c) e += rms(r.bed[static_cast<size_t>(c)]) * rms(r.bed[static_cast<size_t>(c)]);
    return e;
  };
  expect(std::fabs(10 * std::log10(total(b) / total(a))) < 0.1, "between speakers: the level holds (constant power)");
  expect(rms(b.bed[spatial::kR]) > 1e-3 && rms(b.bed[spatial::kBackR]) > 1e-3, "between speakers: R and Rs share it");
}

void testFoldAndStereoOut() {
  const Run r = render(sineSong(SurroundLayout::S51, 110), kRate / 2);
  bool fold = true;
  for (size_t i = 0; i < r.L.size(); ++i) {
    float fl = 0, fr = 0;
    const float* in[6];
    for (int c = 0; c < 6; ++c) in[c] = &r.bed[static_cast<size_t>(c)][i];
    spatial::foldDown(spatial::Layout::S51, in, &fl, &fr, 1);
    fold = fold && std::fabs(fl - r.L[i]) < 1e-6f && std::fabs(fr - r.R[i]) < 1e-6f;
  }
  expect(fold, "the stereo output is the bed's fold-down");
  expect(rms(r.R) > 1e-3 && rms(r.L) < rms(r.R) * 1e-3, "fold: Rs is heard on the right");
  Song off = sineSong(SurroundLayout::Off, 110);
  const Run o = render(off, kRate / 2);
  bool plain = true;
  for (int c = 2; c < spatial::kMaxBed; ++c) plain = plain && rms(o.bed[static_cast<size_t>(c)], 0) == 0;
  expect(plain && o.bed[0] == o.L && o.bed[1] == o.R, "surround off: the bed is L and R, the rest silent");
}

void testOffOnOff() {
  Song s = sineSong(SurroundLayout::Off, 0);
  s.mixer[1].pan = -0.4f;
  s.mixer[1].placed = false;
  s.mixer[1].az = 0;
  const uint64_t before = renderDigest(s, 1.0);
  Document d;
  d.reset(s);
  surround::setLayout(d, SurroundLayout::S71);
  surround::place(d, d.song().mixer[1].id, 135, 0.0);
  const uint64_t on = renderDigest(d.song(), 1.0);
  surround::setLayout(d, SurroundLayout::Off);
  expect(on != before, "on: the sound moves");
  expect(renderDigest(d.song(), 1.0) == before, "stereo -> on -> off renders bit for bit as at first");
}

void testSurroundBus() {
  Song s = sineSong(SurroundLayout::S51, -110);
  s.mixer[2].sbus = true;
  s.mixer[1].sends.clear();
  Send sd;
  sd.to = s.mixer[2].id;
  s.mixer[1].sends.push_back(sd);
  const Run r = render(s, kRate / 2);
  expect(onlyOn(r, spatial::kBackL, spatial::kMaxBed), "surround bus: a track routed into it keeps its place");
  s.mixer[2].volume = 0.0f;
  const Run q = render(s, kRate / 2);
  expect(rms(q.bed[spatial::kBackL]) < 1e-6, "surround bus: its fader sets the bed's level");
}

void testSub() {
  Song s = sineSong(SurroundLayout::S51, 0);
  s.mixer[1].slots[0].plugin.params = {60.0f, 0.0f};
  s.mixer[1].sub = 1.0f;
  const Run lo = render(s, kRate);
  s.mixer[1].slots[0].plugin.params = {2000.0f, 0.0f};
  const Run hi = render(s, kRate);
  expect(rms(lo.bed[spatial::kLfe]) > 0.5 * rms(lo.bed[spatial::kC]), "Sub send: 60 Hz reaches the LFE");
  expect(rms(hi.bed[spatial::kLfe]) < 1e-3 * rms(hi.bed[spatial::kC]), "Sub send: 2 kHz does not (the low-pass)");
  // A centred track whose sides are alike plays as loud as in stereo (the fold-down of C matches L/R).
  const Run st = render(sineSong(SurroundLayout::Off, 0), kRate / 2);
  s.mixer[1].sub = 0.0f;
  const Run cen = render(s, kRate / 2);
  expect(std::fabs(20 * std::log10(rms(cen.L) / rms(st.L))) < 0.1, "a centred track keeps its stereo level");
  s.mixer[1].sub = 0.0f;
  expect(rms(render(s, kRate / 2).bed[spatial::kLfe], 0) == 0, "no Sub send: the LFE is silent");
}

void testDevice() {
  const Song s = sineSong(SurroundLayout::S51, 110);
  ProgramBuilder b;
  AudioEngine e(kRate);
  b.setSampleRate(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  FakeDevice dev(8, 256);
  dev.pull(e, kRate / 2);
  expect(dev.finite() && dev.peak(spatial::kBackR) > 0.01, "device: the bed in map order (Rs is channel 6)");
  bool rest = true;
  for (int c = 0; c < 8; ++c)
    if (c != spatial::kBackR) rest = rest && dev.peak(c) < 1e-6;
  expect(rest, "device: nothing elsewhere; channels 7-8 are the first direct pair after the 5.1 bed");
  expect(e.bedChannels() == 6, "device: the engine reports a 6-channel bed");
}

void testRenderAndThreads() {
  const Song s = sineSong(SurroundLayout::S71, -150, 0.5);
  RenderOptions o;
  o.sampleRate = kRate;
  o.channels = 8;
  o.tail = 0;
  o.patternMode = true;  // (the sine plays in the pattern: the song has no clips)
  o.pattern = s.patterns[0].id;
  const AudioBuffer a = renderSong(s, o);
  o.threads = 4;
  const AudioBuffer b = renderSong(s, o);
  expect(a.channels == 8 && a.frames > 0, "render: 8 planes");
  double back = 0;
  for (size_t i = 0; i < a.frames; ++i) back = std::max(back, static_cast<double>(std::fabs(a.plane(spatial::kBackL)[i])));
  expect(back > 0.01, "render: the bed reaches the planes");
  expect(a.data == b.data, "render: 1 and 4 threads bit for bit");
  const Run t1 = render(s, kRate / 2, 1), t2 = render(s, kRate / 2, 2);
  expect(t1.bed == t2.bed, "engine: 1 and 2 threads bit for bit");
  const Run big = render(s, kRate / 2, 1, 1000);
  expect(big.bed == t1.bed, "engine: block size does not change the bed");
}

void testMoves() {
  // A placement change between two programs glides (no step in the bed).
  Song s = sineSong(SurroundLayout::S51, 30);
  ProgramBuilder b;
  AudioEngine e(kRate);
  b.setSampleRate(kRate);
  e.setThreads(1);
  e.setProgram(b.build(s));
  e.setMode(PlayMode::Pattern);
  e.setPattern(s.patterns[0].id);
  e.play();
  std::vector<float> L(256), R(256);
  std::vector<std::vector<float>> bp(spatial::kMaxBed, std::vector<float>(256));
  float* bed[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) bed[c] = bp[static_cast<size_t>(c)].data();
  std::vector<float> rAll;
  for (int k = 0; k < 40; ++k) {
    if (k == 20) {
      s.mixer[1].az = -30;
      e.setProgram(b.build(s));
    }
    e.process(L.data(), R.data(), 256, nullptr, bed);
    rAll.insert(rAll.end(), bp[spatial::kR].begin(), bp[spatial::kR].end());
  }
  double env0 = 0, envEnd = 0;
  for (size_t i = 19 * 256; i < 20 * 256; ++i) env0 = std::max(env0, static_cast<double>(std::fabs(rAll[i])));
  for (size_t i = 39 * 256; i < 40 * 256; ++i) envEnd = std::max(envEnd, static_cast<double>(std::fabs(rAll[i])));
  expect(env0 > 0.01 && envEnd < env0 * 1e-2, "move: the right speaker hands over to the left");
}

// 170 to -170 degrees is 20 degrees through the back, whatever holds the curve: a pattern played by itself, a pattern
// on the Playlist, an automation clip there, or either one launched live.
void testArcs() {
  auto song = [](bool pattern, bool live) {
    Song s = sineSong(SurroundLayout::S71, 170);
    const ObjectId id = s.mixer[1].id;
    const auto pd = describeParam(s, mixerParam(id, MixerParam::Azimuth));
    const Tick bar = s.barTicks();
    const std::vector<AutoPoint> pts = {{0, static_cast<float>(pd->toNormalized(170)), 0.0f, AutoShape::Curve},
                                        {bar, static_cast<float>(pd->toNormalized(-170)), 0.0f, AutoShape::Curve}};
    Clip c;
    c.id = s.allocateId(), c.track = 0, c.start = 0, c.length = bar;
    if (pattern) {
      setPatternLane(s.patterns[0], id, static_cast<uint32_t>(MixerParam::Azimuth), pts);
      c.kind = ClipKind::Pattern, c.pattern = s.patterns[0].id;
    } else {
      AutomationClip a;
      a.id = s.allocateId(), a.owner = id, a.index = static_cast<uint32_t>(MixerParam::Azimuth), a.points = pts;
      s.automations.push_back(a);
      c.kind = ClipKind::Automation, c.source = a.id;
    }
    s.playlist.push_back(c);
    if (live) s.live.areaEnd = bar;
    return s;
  };
  // What the front pair and the centre get while the source goes round the back, against the back pair.
  auto front = [](const Run& r) {
    const double f = std::max({rms(r.bed[spatial::kL]), rms(r.bed[spatial::kR]), rms(r.bed[spatial::kC])});
    return f / std::max(1e-9, std::max(rms(r.bed[spatial::kBackL]), rms(r.bed[spatial::kBackR])));
  };
  const int frames = static_cast<int>(kRate * 1.8);
  struct Case { const char* name; bool pattern, live; PlayMode mode; };
  for (const Case& k : {Case{"a pattern played by itself", true, false, PlayMode::Pattern}, Case{"a pattern on the Playlist", true, false, PlayMode::Song},
                        Case{"an automation clip", false, false, PlayMode::Song}, Case{"a pattern launched live", true, true, PlayMode::Live},
                        Case{"an automation clip launched live", false, true, PlayMode::Live}}) {
    const Song s = song(k.pattern, k.live);
    const Run r = render(s, frames, 1, 256, k.mode, k.live);
    const double f = front(r);
    expect(rms(r.bed[spatial::kBackL]) > 1e-3 && f < 1e-3,
           (std::string("arc: ") + k.name + " goes round the back, not across the front (front " + std::to_string(f) + " of the back)").c_str());
  }
}

}  // namespace

int main() {
  setTestEffectFactory(&testFactory);
  testSpeakers();
  testFoldAndStereoOut();
  testOffOnOff();
  testSurroundBus();
  testSub();
  testDevice();
  testRenderAndThreads();
  testMoves();
  testArcs();
  return finish();
}
