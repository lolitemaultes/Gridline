// K-480 S3b: "Listen on" (AudioEngine::setListenOn, RenderOptions::listen).
//  - Speakers (the default): as before. A multichannel device gets the bed; stereo gets the fold-down.
//  - Headphones 3D: the stereo out is the Master's bed through the Light binaural renderer, exactly
//    what spatial::BinauralRenderer makes of the bed Speakers gives; a multichannel device gets those
//    two ears on its first pair and silence after them. With surround off it changes nothing.
//  - Stereo fold-down: the fold-down on the first pair, on any device.
//  - Offline renders follow RenderOptions::listen the same way.
//  - Switching on the audio thread's next block allocates nothing.
// Silent; no audio device.
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/Settings.h"
#include "core/Song.h"
#include "engine/AudioEngine.h"
#include "engine/Binaural.h"
#include "engine/Effects.h"
#include "engine/Program.h"
#include "engine/Render.h"
#include "engine/Spatial.h"

namespace {
std::atomic<bool> gCount{false};
std::atomic<long> gAllocs{0};
}  // namespace
void* operator new(std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
// The nothrow forms too (std::stable_sort's buffer): counted, and from the same heap that delete gives back to.
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  return std::malloc(n ? n : 1);
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
  if (gCount.load(std::memory_order_relaxed)) gAllocs.fetch_add(1, std::memory_order_relaxed);
  return std::malloc(n ? n : 1);
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 11
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"  // the replaced operator new is malloc
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { std::free(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { std::free(p); }

using namespace gl;
using spatial::ListenOn;

namespace {

constexpr int kRate = 48000, kBlock = 256, kBlocks = kRate / kBlock;

// The test effect: a 300 Hz sine, 0.25 peak, on both sides.
class TestSine final : public Effect {
 public:
  void process(const PluginState&, const ProcessContext&, float* L, float* R, int n) override {
    for (int i = 0; i < n; ++i, ++t_) L[i] = R[i] = static_cast<float>(0.25 * std::sin(6.283185307179586 * 300.0 * static_cast<double>(t_) / kRate));
  }
  void reset() override { t_ = 0; }

 private:
  long t_ = 0;
};
std::unique_ptr<Effect> testFactory(const std::string& type) {
  if (type == "test.sine") return std::make_unique<TestSine>();
  return nullptr;
}

// 5.1 (or off), insert 1 placed at `az` with no spread.
Song song(bool surround, float az = 70.0f) {
  Song s = makeEmptySong();
  s.mixer[1].slots[0].plugin.type = "test.sine";
  if (surround) s.surround.layout = SurroundLayout::S51;
  s.mixer[1].placed = true;
  s.mixer[1].az = az;
  s.mixer[1].spread = 0.0f;
  return s;
}

std::unique_ptr<AudioEngine> engine(const Song& s) {
  ProgramBuilder b;
  b.setSampleRate(kRate);
  auto e = std::make_unique<AudioEngine>(kRate);
  e->setThreads(1);
  e->setProgram(b.build(s));
  e->setMode(PlayMode::Pattern);
  e->setPattern(s.patterns[0].id);
  e->play();
  return e;
}

struct Out {
  std::vector<float> L, R;
  std::vector<std::vector<float>> bed = std::vector<std::vector<float>>(spatial::kMaxBed);
};

// One second through process(); with `withBed`, the bed planes too.
Out stereo(const Song& s, ListenOn mode, bool withBed = false) {
  auto e = engine(s);
  e->setListenOn(mode);
  Out o;
  std::vector<float> l(kBlock), r(kBlock);
  std::vector<std::vector<float>> bp(spatial::kMaxBed, std::vector<float>(kBlock));
  float* bed[spatial::kMaxBed];
  for (int c = 0; c < spatial::kMaxBed; ++c) bed[c] = bp[static_cast<size_t>(c)].data();
  for (int k = 0; k < kBlocks; ++k) {
    e->process(l.data(), r.data(), kBlock, nullptr, withBed ? bed : nullptr);
    o.L.insert(o.L.end(), l.begin(), l.end());
    o.R.insert(o.R.end(), r.begin(), r.end());
    for (int c = 0; c < spatial::kMaxBed && withBed; ++c) o.bed[static_cast<size_t>(c)].insert(o.bed[static_cast<size_t>(c)].end(), bp[static_cast<size_t>(c)].begin(), bp[static_cast<size_t>(c)].end());
  }
  return o;
}

// What the Light renderer makes of a bed, in the same blocks.
Out binauralOf(const Out& bed, spatial::Layout lay) {
  spatial::BinauralRenderer br;
  br.configure(lay, kRate, spatial::Listener{}, 120.0);
  Out o;
  o.L.resize(bed.bed[0].size()), o.R.resize(bed.bed[0].size());
  for (size_t at = 0; at < o.L.size(); at += kBlock) {
    const float* planes[spatial::kMaxBed];
    for (int c = 0; c < spatial::kMaxBed; ++c) planes[c] = bed.bed[static_cast<size_t>(c)].data() + at;
    br.process(planes, o.L.data() + at, o.R.data() + at, kBlock);
  }
  return o;
}

double energy(const std::vector<float>& x) {
  double e = 0;
  for (float v : x) e += static_cast<double>(v) * v;
  return e;
}

// The device path: one second of `ch` interleaved channels, split per channel.
std::vector<std::vector<float>> device(const Song& s, ListenOn mode, int ch) {
  auto e = engine(s);
  e->setListenOn(mode);
  std::vector<float> buf(static_cast<size_t>(kBlock * ch));
  std::vector<std::vector<float>> out(static_cast<size_t>(ch));
  for (int k = 0; k < kBlocks; ++k) {
    e->processInterleaved(buf.data(), kBlock, ch);
    for (int i = 0; i < kBlock; ++i)
      for (int c = 0; c < ch; ++c) out[static_cast<size_t>(c)].push_back(buf[static_cast<size_t>(i * ch + c)]);
  }
  return out;
}

void testDefault() {
  AudioEngine e(kRate);
  expect(e.listenOn() == ListenOn::Speakers, "listen on: Speakers by default");
  RenderOptions o;
  expect(o.listen == ListenOn::Speakers, "renders: Speakers by default");
  bool names = true;
  for (ListenOn m : {ListenOn::Speakers, ListenOn::Headphones, ListenOn::StereoFold}) names = names && spatial::listenOnFromName(spatial::listenOnName(m)) == m;
  expect(names && spatial::listenOnFromName("") == ListenOn::Speakers && spatial::listenOnFromName("x") == ListenOn::Speakers,
         "the setting's words: each mode round-trips, anything else is Speakers");
  Settings st;
  const bool def = st.getString("audio.listenOn") == "speakers";
  st.set("audio.listenOn", std::string("headphones"));
  expect(def && spatial::listenOnFromName(st.getString("audio.listenOn")) == ListenOn::Headphones,
         "audio.listenOn: speakers by default, and it takes headphones");
}

void testHeadphones() {
  const Song s = song(true);
  const Out speakers = stereo(s, ListenOn::Speakers, true);
  const Out want = binauralOf(speakers, spatial::Layout::S51);
  const Out hp = stereo(s, ListenOn::Headphones);
  expect(energy(want.L) > 1.0 && hp.L == want.L && hp.R == want.R, "Headphones 3D: the bed through the binaural renderer, bit for bit");
  expect(hp.L != speakers.L, "Headphones 3D: not the fold-down");
  // At 300 Hz the head shadows little (Brown & Duda: about 1 dB at 70 degrees); the ILD itself is
  // checked at 4 and 8 kHz in test_k480_binaural.
  expect(energy(hp.R) > 1.07 * energy(hp.L), "Headphones 3D: a source on the right is louder in the right ear");
  const Out fold = stereo(s, ListenOn::StereoFold);
  expect(fold.L == speakers.L && fold.R == speakers.R, "Stereo fold-down: the fold-down");
}

void testSurroundOff() {
  const Song s = song(false);
  const Out a = stereo(s, ListenOn::Speakers), b = stereo(s, ListenOn::Headphones), c = stereo(s, ListenOn::StereoFold);
  expect(energy(a.L) > 1.0 && a.L == b.L && a.R == b.R && a.L == c.L && a.R == c.R, "surround off: every listen mode plays the same stereo");
}

void testDevice() {
  const Song s = song(true);
  const Out speakers = stereo(s, ListenOn::Speakers, true);
  const Out want = binauralOf(speakers, spatial::Layout::S51);
  auto silentFrom = [](const std::vector<std::vector<float>>& d, size_t c0) {
    for (size_t c = c0; c < d.size(); ++c)
      if (energy(d[c]) != 0.0) return false;
    return true;
  };
  const auto sp = device(s, ListenOn::Speakers, 6);
  double rest = 0;
  for (size_t c = 2; c < 6; ++c) rest += energy(sp[c]);
  expect(rest > 1.0, "6-channel device, Speakers: the bed's other speakers sound");
  const auto hp = device(s, ListenOn::Headphones, 6);
  expect(hp[0] == want.L && hp[1] == want.R && silentFrom(hp, 2), "6-channel device, Headphones 3D: the two ears first, then silence");
  const auto fd = device(s, ListenOn::StereoFold, 6);
  expect(fd[0] == speakers.L && fd[1] == speakers.R && silentFrom(fd, 2), "6-channel device, Stereo fold-down: the fold-down first, then silence");
  const auto st = device(s, ListenOn::Headphones, 2);
  expect(st[0] == want.L && st[1] == want.R, "stereo device, Headphones 3D: the two ears");
}

void testRender() {
  Song s = song(true);
  RenderOptions o;
  o.sampleRate = kRate;
  o.patternMode = true;
  o.pattern = s.patterns[0].id;
  o.channels = 6;
  const AudioBuffer sp = renderSong(s, o);
  o.listen = ListenOn::Headphones;
  const AudioBuffer hp = renderSong(s, o);
  o.channels = 2;
  const AudioBuffer hp2 = renderSong(s, o);
  const size_t n = sp.frames;
  bool rest = n > 0;
  double spRest = 0;
  for (size_t c = 2; c < 6 && rest; ++c) {
    for (size_t i = 0; i < n; ++i) rest = rest && hp.plane(c)[i] == 0.0f;
    for (size_t i = 0; i < n; ++i) spRest += static_cast<double>(sp.plane(c)[i]) * sp.plane(c)[i];
  }
  bool same = n > 0 && hp2.frames == n;
  bool differs = false;
  for (size_t i = 0; i < n && same; ++i) {
    same = hp.plane(0)[i] == hp2.plane(0)[i] && hp.plane(1)[i] == hp2.plane(1)[i];
    differs = differs || hp.plane(0)[i] != sp.plane(0)[i];
  }
  expect(spRest > 0.0 && rest, "render to 6 planes, Headphones 3D: the ears, the other planes silent");
  expect(same && differs, "render, Headphones 3D: the same ears in 2 or 6 planes, not the fold-down");
}

// The measured head: a choice of its own, heard as its renderer makes it, reached without a click while playing.
void testMeasured() {
  RenderOptions o;
  RenderJob job;
  Settings st;
  expect(!o.measuredHead && !job.measuredHead && st.getString("audio.headphoneHead") == "calculated", "the calculated head by default: playing, renders and the setting");
  spatial::setMeasuredHeadFile("no/such/file.bin");
  expect(!spatial::measuredHeadThere() && !spatial::measuredHeadFor(kRate), "no file: no measured head");
  const Song s = song(true);
  const Out light = stereo(s, ListenOn::Headphones);
  spatial::setMeasuredHeadFile("assets/hrir/sadie2_ku100_h0_48k.bin");
  const spatial::MeasuredHead* head = spatial::measuredHeadFor(kRate);
  expect(spatial::measuredHeadThere() && head && head == spatial::measuredHeadFor(kRate), "the shipped file: one head for a rate, kept");
  if (!head) return;

  // From the first block: exactly the bed through the measured renderer.
  const Out speakers = stereo(s, ListenOn::Speakers, true);
  spatial::BinauralRenderer br;
  br.configure(spatial::Layout::S51, kRate, spatial::Listener{}, 120.0, head);
  // The switch at half a second and back at 0.8 s.
  auto e = engine(s);
  e->setListenOn(ListenOn::Headphones);
  Out sw;
  std::vector<float> l(kBlock), r(kBlock), want[2];
  long allocs = 0;
  for (int k = 0; k < kBlocks; ++k) {
    if (k == kBlocks / 2) e->setMeasuredHead(head);
    if (k == kBlocks * 8 / 10) e->setMeasuredHead(nullptr);
    gAllocs = 0, gCount = true;
    e->process(l.data(), r.data(), kBlock);
    gCount = false, allocs += gAllocs.load();
    sw.L.insert(sw.L.end(), l.begin(), l.end()), sw.R.insert(sw.R.end(), r.begin(), r.end());
    const float* planes[spatial::kMaxBed];
    for (int c = 0; c < spatial::kMaxBed; ++c) planes[c] = speakers.bed[static_cast<size_t>(c)].data() + static_cast<size_t>(k) * kBlock;
    br.process(planes, l.data(), r.data(), kBlock);
    want[0].insert(want[0].end(), l.begin(), l.end()), want[1].insert(want[1].end(), r.begin(), r.end());
  }
  auto near = [](const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to) {
    float most = 0;
    for (size_t i = from; i < to; ++i) most = std::max(most, std::fabs(a[i] - b[i]));
    return most;
  };
  const size_t half = static_cast<size_t>(kBlocks / 2) * kBlock, back = static_cast<size_t>(kBlocks * 8 / 10) * kBlock, all = sw.L.size();
  expect(near(sw.L, light.L, 0, half) == 0.0f && near(light.L, want[0], half, all) > 0.005f, "before the switch: the calculated head; the measured one sounds different");
  expect(near(sw.L, want[0], half + 4096, back) == 0.0f && near(sw.R, want[1], half + 4096, back) == 0.0f, "after it: the bed through the measured head, bit for bit");
  expect(near(sw.L, light.L, back + 4096, all) == 0.0f, "and back to the calculated head");
  // A click is a jump the 300 Hz tone does not make: its third difference is 6e-5 of its height, a step's is the step itself.
  auto jump = [](const std::vector<float>& x, size_t from, size_t to) {
    double most = 0;
    for (size_t i = from + 3; i < to; ++i) most = std::max(most, std::fabs(static_cast<double>(x[i]) - 3.0 * static_cast<double>(x[i - 1]) + 3.0 * static_cast<double>(x[i - 2]) - static_cast<double>(x[i - 3])));
    return most;
  };
  const double calm = std::max({jump(light.L, 4096, all), jump(want[0], 4096, all), jump(light.R, 4096, all), jump(want[1], 4096, all)});
  const double most = std::max(jump(sw.L, 4096, all), jump(sw.R, 4096, all));
  expect(most < 2 * calm, ("switching while playing: no click (steepest " + std::to_string(most * 1e6) + "e-6, the tone alone " + std::to_string(calm * 1e6) + "e-6)").c_str());
  expect(allocs == 0, "switching while playing: no allocation");

  // A render follows its own choice.
  o.sampleRate = kRate, o.patternMode = true, o.pattern = s.patterns[0].id, o.listen = ListenOn::Headphones;
  const AudioBuffer a = renderSong(s, o);
  o.measuredHead = true;
  const AudioBuffer b = renderSong(s, o);
  bool differs = false;
  for (size_t i = 0; i < std::min(a.frames, b.frames); ++i) differs = differs || std::fabs(a.plane(0)[i] - b.plane(0)[i]) > 0.005f;
  expect(a.frames == b.frames && differs, "a render through the measured head");
}

void testNoAlloc() {
  auto e = engine(song(true));
  std::vector<float> l(kBlock), r(kBlock), dev(kBlock * 8);
  long allocs = 0;
  const ListenOn modes[] = {ListenOn::Headphones, ListenOn::StereoFold, ListenOn::Speakers, ListenOn::Headphones};
  for (int k = 0; k < 40; ++k) {
    e->setListenOn(modes[(k / 5) % 4]);
    gAllocs = 0;
    gCount = true;
    if (k % 2)
      e->processInterleaved(dev.data(), kBlock, 8);
    else
      e->process(l.data(), r.data(), kBlock);
    gCount = false;
    allocs += gAllocs.load();
  }
  expect(allocs == 0, "switching listen modes while playing: no allocation");
}

}  // namespace

int main() {
  setTestEffectFactory(&testFactory);
  testDefault();
  testHeadphones();
  testSurroundOff();
  testDevice();
  testRender();
  testNoAlloc();
  testMeasured();
  return finish();
}
