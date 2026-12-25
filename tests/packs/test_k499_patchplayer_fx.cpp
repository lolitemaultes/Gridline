// Gridline - K-499 batch 4 (GitHub #93 item 9): Patch Player's built-in reverb and chorus.
//   Each effect has On, Route (Built-in / To mixer), Amount (100 % = the SoundFont's own sends), and Room (reverb)
//   or Rate and Depth (chorus). Built-in: each voice sends its zone's own amount (generators 15 / 16, plus the
//   modulators) into Gridline's reverb and chorus inside the player, mixed into its output; the two extra outputs
//   stay silent. To mixer: today's routing (the Reverb / Chorus send levels on outputs 2 and 3). New instances
//   start Built-in; states saved before (shorter) open To mixer and render bit for bit as before.
// The new parameters are found by name, so this test also builds against the code before the change (where
// those checks fail).
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <cstring>
#include <string>
#include <vector>
#include <cstdio>
#include "../Check.h"
#include "../Hermetic.h"
#include "core/PluginInfo.h"
#include "core/Song.h"
#include "packs/samplers/patchplayer.h"
#include "patchplayer_rig.h"

// Every allocation counted, so the test can tell that the player allocates nothing while it plays.
static std::atomic<long> gAllocs{0};
void* operator new(std::size_t n) {
  ++gAllocs;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
  ++gAllocs;
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
#include "../AllocCounter.h"  // the nothrow forms, through this file's own new / delete (ASan pairs match)

using namespace gl;
using namespace gl::packs::samplers;
using namespace pptest;
using namespace sf2t;

namespace {

int idx(const char* name) {
  const PluginInfo* info = findPlugin(kPatchPlayerType);
  if (!info) return -1;
  for (size_t i = 0; i < info->params.size(); ++i)
    if (info->params[i].name == name) return static_cast<int>(i);
  return -1;
}

// A bank whose instrument has two key zones: below C4 no sends, from C4 up reverb 50 % and chorus 30 %.
// Program 1 plays the same tone with no sends anywhere.
std::string makeFxFont() {
  Bank b;
  b.name = "Sends";
  b.samples.push_back(sf2t::Sample{"Tone", sine(4410, 60, 12000), {}, {}, 44100, 60, 0, 441, 4410, 1, 0});
  std::vector<int16_t> noise(4410);
  uint32_t seed = 12345;
  for (auto& v : noise) seed = seed * 1664525u + 1013904223u, v = static_cast<int16_t>(static_cast<int32_t>(seed >> 16) % 16000 - 8000);
  b.samples.push_back(sf2t::Sample{"Noise", noise, {}, {}, 44100, 60, 0, 441, 4410, 1, 0});
  Inst zoned{"Zoned", {sf2t::Zone{}.g(AttackVolEnv, -12000).g(ReleaseVolEnv, -12000).g(SampleModes, 1),
                       sf2t::Zone{}.range(KeyRange, 0, 59).g(SampleId, 0),
                       sf2t::Zone{}.range(KeyRange, 60, 127).g(Reverb, 500).g(Chorus, 300).g(SampleId, 0)}};
  Inst plain{"Plain", {sf2t::Zone{}.g(AttackVolEnv, -12000).g(ReleaseVolEnv, -12000).g(SampleModes, 1).g(SampleId, 0)}};
  Inst hiss{"Hiss", {sf2t::Zone{}.g(AttackVolEnv, -12000).g(ReleaseVolEnv, -12000).g(SampleModes, 1).g(Reverb, 500).g(SampleId, 1)}};
  b.insts = {zoned, plain, hiss};
  b.presets = {Preset{"Zoned", 0, 0, {sf2t::Zone{}.g(Instrument, 0)}}, Preset{"Plain", 1, 0, {sf2t::Zone{}.g(Instrument, 1)}},
               Preset{"Hiss", 2, 0, {sf2t::Zone{}.g(Instrument, 2)}}};
  return writeBank(b, "k499_sends.sf2");
}

// A rig as a new instance plays: the shared rig pins the effects To mixer (the route its older tests cover).
struct NewRig : Rig {
  NewRig(const std::string& path, int bank, int program) : Rig(path, bank, program) {
    const PluginState fresh = defaultPluginState(kPatchPlayerType);
    for (const char* n : {"Reverb route", "Chorus route"}) {
      const int i = idx(n);
      if (i >= 0 && static_cast<size_t>(i) < st.params.size() && static_cast<size_t>(i) < fresh.params.size())
        st.params[static_cast<size_t>(i)] = fresh.params[static_cast<size_t>(i)];
    }
  }
};

struct Out {
  std::vector<float> L, R, rev, cho;
};

// A note held for `hold` frames, then released, then `tail` frames more.
Out play(Rig& r, int key, size_t hold = 6000, size_t tail = 30000, int block = 256) {
  Out o;
  r.gen->noteOn(7, key, 1.f, 0);
  r.run(o.L, o.R, hold, block, &o.rev, &o.cho);
  r.gen->noteOff(7, 0);
  r.run(o.L, o.R, tail, block, &o.rev, &o.cho);
  return o;
}

uint64_t hashOf(const Out& o) {
  uint64_t h = 1469598103934665603ull;
  for (const std::vector<float>* v : {&o.L, &o.R, &o.rev, &o.cho})
    for (float f : *v) {
      uint32_t u;
      std::memcpy(&u, &f, 4);
      for (int k = 0; k < 4; ++k) h = (h ^ ((u >> (8 * k)) & 0xFF)) * 1099511628211ull;
    }
  return h;
}

float maxDiff(const std::vector<float>& a, const std::vector<float>& b) {
  float d = a.size() == b.size() ? 0.f : 1e9f;
  for (size_t i = 0; i < a.size() && i < b.size(); ++i) d = std::max(d, std::fabs(a[i] - b[i]));
  return d;
}

bool finiteAll(const Out& o) {
  for (const std::vector<float>* v : {&o.L, &o.R, &o.rev, &o.cho})
    for (float f : *v)
      if (!std::isfinite(f)) return false;
  return true;
}

// A state saved before the built-in effects: only the parameters up to Mod wheel.
void makeOld(Rig& r) {
  r.st.params.resize(static_cast<size_t>(PpModWheel) + 1);
  normalizePluginState(r.st);
}

void setP(Rig& r, int i, float v) {
  if (i >= 0 && i < static_cast<int>(r.st.params.size())) r.st.params[static_cast<size_t>(i)] = v;
}

// The base build's render of an old state (sends 40 % / 20 %, key 64): Gridline before K-499 batch 4
// (8869034, Linux x86-64, GCC, Release). Another platform's maths library may round differently, so the hash
// is compared there only; everywhere, To mixer must equal the old path (below).
#if defined(__linux__) && defined(__x86_64__) && defined(__GNUC__) && !defined(__clang__)
constexpr uint64_t kOldHash = 0x5e82c791633d2b8full;
#else
constexpr uint64_t kOldHash = 0;
#endif

}  // namespace

int main(int argc, char** argv) {
  gl::test::hermeticTestEnv("k499fx");  // the SoundFont below goes into a folder of the test's own, on every system
  const bool printHash = argc > 1 && std::string(argv[1]) == "--hash";
  const int revOn = idx("Reverb on"), revRoute = idx("Reverb route"), revAmt = idx("Reverb amount"), revRoom = idx("Reverb room"),
            revTone = idx("Reverb tone");
  const int choOn = idx("Chorus on"), choRoute = idx("Chorus route"), choAmt = idx("Chorus amount"), choRate = idx("Chorus rate"),
            choDepth = idx("Chorus depth");
  const bool have = revOn >= 0 && revRoute >= 0 && revAmt >= 0 && revRoom >= 0 && revTone >= 0 && choOn >= 0 && choRoute >= 0 && choAmt >= 0 &&
                    choRate >= 0 && choDepth >= 0;
  expect(have, "the reverb and chorus parameters exist (on, route, amount, room / rate, depth)");
  expect(revOn > PpModWheel && choDepth > PpModWheel, "they come after the parameters saved before (indices stay)");
  const std::string font = makeFxFont();

  // ---- an old project: bit for bit as before ----
  {
    Rig r(font, 0, 0);
    makeOld(r);
    r.set(PpReverb, 0.4f), r.set(PpChorus, 0.2f);
    const Out o = play(r, 64);
    const uint64_t h = hashOf(o);
    if (printHash) std::printf("old-state hash: 0x%016llxull\n", static_cast<unsigned long long>(h));
    expect(kOldHash == 0 || h == kOldHash, "an old project renders bit for bit as before (main and both send outputs)");
    expect(r.st.params.size() == PpCount, "an old state is padded to every parameter");
    expect(revRoute >= 0 && r.st.params[static_cast<size_t>(revRoute)] == 1.f && choRoute >= 0 && r.st.params[static_cast<size_t>(choRoute)] == 1.f,
           "an old state opens with the effects To mixer (built-in off)");
    expect(peak(o.rev) > 0.f && peak(o.cho) > 0.f, "... and its sends still reach outputs 2 and 3");
  }

  // ---- a new instance: built-in on, the SoundFont's own amounts ----
  {
    PluginState fresh = defaultPluginState(kPatchPlayerType);
    setPatch(fresh, font, 0, 0, "Zoned");
    auto at = [&](int i) { return i >= 0 && i < static_cast<int>(fresh.params.size()) ? fresh.params[static_cast<size_t>(i)] : -1.f; };
    expect(at(revOn) == 1.f && at(choOn) == 1.f, "a new instance has both effects on");
    expect(at(revRoute) == 0.f && at(choRoute) == 0.f, "... Built-in");
    expect(std::fabs(at(revAmt) - 1.f) < 1e-6f && std::fabs(at(choAmt) - 1.f) < 1e-6f, "... at the SoundFont's own amounts (100 %)");
  }

  // ---- built-in on / off levels; per-zone sends ----
  {
    NewRig on(font, 0, 0), off(font, 0, 0);
    setP(off, revOn, 0), setP(off, choOn, 0);
    const Out a = play(on, 72), b = play(off, 72);  // the zone with sends
    const size_t rel = 6000 + 8000;                    // well after the release
    const float tailOn = rms(a.L, rel, rel + 10000), tailOff = rms(b.L, rel, rel + 10000);
    expect(tailOff < 1e-6f, "effects off: nothing after the note");
    expect(tailOn > 1e-3f, "built-in reverb on: a tail after the note");
    float wet = 0;
    for (size_t i = 2000; i < 6000; ++i) wet = std::max(wet, std::fabs(a.L[i] - b.L[i]));
    expect(wet > 1e-3f, "built-in on: the effects are heard while the note plays");
    expect(peak(a.rev) == 0.f && peak(a.cho) == 0.f, "built-in: outputs 2 and 3 stay silent (nothing reaches a mixer twice)");
    expect(peak(b.rev) == 0.f && peak(b.cho) == 0.f, "off: outputs 2 and 3 silent");

    NewRig on2(font, 0, 0), off2(font, 0, 0);
    setP(off2, revOn, 0), setP(off2, choOn, 0);
    const Out c = play(on2, 48), d = play(off2, 48);  // the zone without sends
    expect(maxDiff(c.L, d.L) == 0.f && maxDiff(c.R, d.R) == 0.f, "per zone: a zone with no sends is dry with the effects on");
    // The Reverb / Chorus send knobs (To mixer) do not reach the built-in effects.
    NewRig on3(font, 0, 0);
    on3.set(PpReverb, 1.f), on3.set(PpChorus, 1.f);
    const Out e = play(on3, 48);
    expect(maxDiff(e.L, d.L) == 0.f, "per zone: not the flattened maximum (the zone's own 0 stays 0)");

    // Reverb alone: its tail scales with Amount.
    NewRig r1(font, 0, 0), r2(font, 0, 0);
    setP(r1, choOn, 0), setP(r2, choOn, 0);
    setP(r2, revAmt, 2.f);
    const Out f = play(r1, 72), g = play(r2, 72);
    const float t1 = rms(f.L, rel, rel + 10000), t2 = rms(g.L, rel, rel + 10000);
    expect(t1 > 0 && std::fabs(t2 / std::max(t1, 1e-9f) - 2.f) < 0.02f, "Amount 200 %: the reverb tail is twice as loud");
    NewRig r0(font, 0, 0);
    setP(r0, choOn, 0), setP(r0, revAmt, 0.f);
    const Out h = play(r0, 72);
    expect(maxDiff(h.L, b.L) == 0.f, "Amount 0: dry");
    // A larger room: a longer tail.
    NewRig small(font, 0, 0), big(font, 0, 0);
    setP(small, choOn, 0), setP(big, choOn, 0), setP(small, revRoom, 0.1f), setP(big, revRoom, 0.9f);
    const Out s = play(small, 72), l = play(big, 72);
    const size_t late = 6000 + 25000;
    expect(rms(l.L, late, late + 4000) > 2.f * rms(s.L, late, late + 4000), "Room: a larger room rings longer");
    // Tone: the wet sound's highs (first differences of the tail against its level) grow from 0 to 100 % (a noise
    // patch: the whole spectrum goes in).
    {
      auto hf = [&](float tone) {
        NewRig r(font, 0, 2);
        setP(r, choOn, 0), setP(r, revTone, tone);
        const Out o = play(r, 60);  // the tail after the release is all reverb
        double d = 0, e = 0;
        for (size_t i = rel; i < rel + 10000 && i < o.L.size(); ++i) {
          const double x = o.L[i], dx = static_cast<double>(o.L[i]) - static_cast<double>(o.L[i - 1]);
          d += dx * dx, e += x * x;
        }
        return std::make_pair(e > 0 ? d / e : 0.0, finiteAll(o));
      };
      const auto dark = hf(0.f), bright = hf(1.f);
      expect(have && bright.first > 1.5 * dark.first, "Tone: 100 % leaves more highs in the reverb than 0 %");
      expect(dark.second && bright.second, "Tone at 0 and 100 %: finite output");
    }
    // Chorus alone: heard while the note plays, gone soon after it.
    NewRig c1(font, 0, 0);
    setP(c1, revOn, 0);
    const Out k = play(c1, 72);
    float cw = 0;
    for (size_t i = 2000; i < 6000; ++i) cw = std::max(cw, std::fabs(k.L[i] - b.L[i]));
    expect(cw > 1e-3f && rms(k.L, rel, rel + 10000) < 1e-6f, "chorus alone: heard with the note, no tail");
  }

  // ---- To mixer on a new instance: today's routing ----
  {
    Rig mix(font, 0, 0), old(font, 0, 0);
    setP(mix, revRoute, 1), setP(mix, choRoute, 1);
    makeOld(old);
    for (Rig* r : {&mix, &old}) r->set(PpReverb, 0.4f), r->set(PpChorus, 0.2f);
    const Out a = play(mix, 64), b = play(old, 64);
    expect(hashOf(a) == hashOf(b) && have, "To mixer: exactly as an old project (sends on outputs 2 and 3, no built-in effect)");
    Rig mute(font, 0, 0);
    setP(mute, revRoute, 1), setP(mute, choRoute, 1), setP(mute, revOn, 0), setP(mute, choOn, 0);
    mute.set(PpReverb, 0.4f), mute.set(PpChorus, 0.2f);
    const Out m = play(mute, 64);
    expect(have && peak(m.rev) == 0.f && peak(m.cho) == 0.f && maxDiff(m.L, b.L) == 0.f, "To mixer, effect off: its output is silent, the dry sound the same");
  }

  // ---- nothing allocated while it plays (built-in effects on, notes starting and ending) ----
  {
    NewRig r(font, 0, 0);
    std::vector<float> L(512), R(512);
    r.gen->process(r.st, r.aux, r.ctx, L.data(), R.data(), 512);  // (a first block: the rate is set)
    const long before = gAllocs.load();
    for (int b = 0; b < 400; ++b) {
      if (b == 10) r.gen->noteOn(3, 72, 1.f, 0);
      if (b == 20) r.gen->noteOn(4, 48, 0.8f, 100);
      if (b == 120) r.gen->noteOff(3, 0), r.gen->noteOff(4, 0);
      std::fill(L.begin(), L.end(), 0.f), std::fill(R.begin(), R.end(), 0.f);
      r.gen->process(r.st, r.aux, r.ctx, L.data(), R.data(), 512);
    }
    expect(have && gAllocs.load() == before, "built-in effects: nothing allocated while playing");
  }

  // ---- block-size invariance ----
  {
    std::vector<Out> outs;
    for (int block : {64, 256, 1000}) {
      NewRig r(font, 0, 0);
      outs.push_back(play(r, 72, 6000, 12000, block));
    }
    expect(maxDiff(outs[0].L, outs[1].L) < 1e-6f && maxDiff(outs[0].R, outs[2].R) < 1e-6f, "built-in effects: the same at any block size");
  }

  // ---- extremes and sample rates: finite, bounded ----
  {
    bool fine = true;
    float worst = 0;
    const float rooms[] = {0.f, 1.f}, rates[] = {0.f, 1e3f}, depths[] = {0.f, 1.f}, amts[] = {0.f, 2.f};
    for (float room : rooms)
      for (float rate : rates)
        for (float depth : depths)
          for (float amt : amts) {
            NewRig r(font, 0, 0);
            setP(r, revRoom, room), setP(r, revTone, 1.f - room), setP(r, choRate, rate), setP(r, choDepth, depth), setP(r, revAmt, amt), setP(r, choAmt, amt);
            const Out o = play(r, 72, 4000, 8000);
            fine = fine && finiteAll(o);
            worst = std::max(worst, peak(o.L));
          }
    expect(fine && worst < 8.f, "extreme settings: finite, bounded output");
    for (double sr : {22050.0, 48000.0, 96000.0, 192000.0}) {
      NewRig r(font, 0, 0);
      r.ctx.sampleRate = sr;
      const Out o = play(r, 72, 6000, 20000);
      expect(finiteAll(o) && rms(o.L, 6000 + 8000, 6000 + 16000) > 1e-4f && have, ("built-in effects at " + std::to_string(static_cast<int>(sr)) + " Hz").c_str());
    }
  }

  // ---- states of every length normalize ----
  {
    bool ok = true;
    for (size_t n = 0; n <= static_cast<size_t>(PpCount) + 2; ++n) {
      PluginState s = defaultPluginState(kPatchPlayerType);
      s.params.resize(n, 0.f);
      normalizePluginState(s);
      ok = ok && s.params.size() == static_cast<size_t>(PpCount);
      const bool old = n >= 1 && n <= static_cast<size_t>(PpModWheel) + 1;  // (an empty state is a new one)
      if (old && revRoute >= 0) ok = ok && s.params[static_cast<size_t>(revRoute)] == 1.f && s.params[static_cast<size_t>(choRoute)] == 1.f;
    }
    expect(ok && have, "short and long states normalize; every old length opens To mixer");
  }

  // ---- routing the sends to mixer tracks switches both effects To mixer ----
  {
    Song s;
    ensureMixer(s, 4);
    Channel c;
    c.id = s.allocateId();
    c.name = "Keys";
    c.plugin = defaultPluginState(kPatchPlayerType);
    setPatch(c.plugin, font, 0, 0, "Zoned");
    s.channels.push_back(c);
    expect(routePatchSends(s, c.id), "sends routed");
    const Channel* cc = s.channel(c.id);
    expect(have && cc && cc->plugin.params[static_cast<size_t>(revRoute)] == 1.f && cc->plugin.params[static_cast<size_t>(choRoute)] == 1.f,
           "routing to the mixer switches both effects To mixer");
  }
  return finish();
}
