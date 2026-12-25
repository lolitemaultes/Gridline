// Gridline - K-541 Furrow (gl.furrow): the four LFOs and their links: the data in a saved song, how far and how fast a
// linked knob moves, clocks and restarts, and that none of it clicks or depends on the block size.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "../Check.h"
#include "core/Document.h"
#include "core/PluginInfo.h"
#include "core/Project.h"
#include "core/Song.h"
#include "engine/Effects.h"
#include "engine/Generators.h"
#include "engine/Render.h"
#include "packs/Packs.h"
#include "packs/furrow/furrow.h"
#include "packs/furrow/furrow_mod.h"

using namespace gl;
namespace fw = gl::packs::furrow;

namespace {

constexpr double kFs = 48000, kPi = 3.14159265358979323846;
using Sets = std::vector<std::pair<int, float>>;
using Links = std::vector<fw::ModLink>;
struct Stereo {
  std::vector<float> l, r;
};
fw::ModLink link(int lfo, int param, float amount, bool up = false) { return {0, lfo, param, amount, up}; }

// The plugin with nothing but its output level: a tone comes through as it is.
PluginState state(const Sets& sets, const Links& links, const std::vector<LfoPoint>& shape = {}) {
  PluginState st;
  st.type = "gl.furrow";
  normalizePluginState(st);
  for (const auto& [p, v] : sets) st.params[static_cast<size_t>(p)] = v;
  fw::ModData m;
  m.links = links, m.points[0] = shape;
  st.data = fw::writeMod(m);
  return st;
}
Sets plain(const Sets& more = {}) {
  Sets s = {{fw::FwCount, 0.f}, {fw::FwAuto, 0.f}};
  s.insert(s.end(), more.begin(), more.end());
  return s;
}
constexpr int L1(fw::LfoField f) { return fw::lfoParam(0, f); }

using Tweak = std::function<void(ProcessContext&, PluginState&, ChannelAux&, int)>;
Stereo through(PluginState st, Stereo io, int block = 256, const Tweak& tweak = {}, double songBeats = -1, double fs = kFs, double tempo = 120) {
  auto fx = createEffect("gl.furrow");
  ChannelAux aux;
  packs::prepareAux(st, aux);
  ProcessContext ctx;
  ctx.sampleRate = fs, ctx.tempo = tempo, ctx.playing = songBeats >= 0;
  const int n = static_cast<int>(io.l.size());
  for (int i = 0; i < n; i += block) {
    if (songBeats >= 0) ctx.tick = (songBeats + i / fs * (tempo / 60)) * ctx.ppq;
    if (tweak) tweak(ctx, st, aux, i);
    fx->processAux(st, aux, ctx, io.l.data() + i, io.r.data() + i, std::min(block, n - i));
  }
  return io;
}
Stereo tone(double seconds, double f = 6000, double fs = kFs) {
  Stereo s;
  s.l.resize(static_cast<size_t>(seconds * fs));
  for (size_t i = 0; i < s.l.size(); ++i) s.l[i] = static_cast<float>(0.1 * std::sin(2 * kPi * f * static_cast<double>(i) / fs));
  s.r = s.l;
  return s;
}
Stereo noise(int n, uint32_t seed = 1) {
  Stereo s;
  for (int i = 0; i < 2 * n; ++i) {
    seed = seed * 1664525u + 1013904223u;
    (i % 2 ? s.r : s.l).push_back(0.25f * (static_cast<float>(seed >> 8) / 8388608.0f - 1.0f));
  }
  return s;
}
// The level (dB) of the tone of 0.1, every millisecond.
std::vector<double> levels(const std::vector<float>& v) {
  std::vector<double> d;
  for (size_t i = 0; i + 48 <= v.size(); i += 48) {
    double e = 0;
    for (size_t k = i; k < i + 48; ++k) e += static_cast<double>(v[k]) * static_cast<double>(v[k]);
    d.push_back(10 * std::log10(e / 24 + 1e-20) + 20);
  }
  return d;
}
double top(const std::vector<double>& v, size_t from = 0) { return *std::max_element(v.begin() + static_cast<long>(from), v.end()); }
double low(const std::vector<double>& v, size_t from = 0) { return *std::min_element(v.begin() + static_cast<long>(from), v.end()); }
bool finite(const Stereo& s) {
  for (size_t i = 0; i < s.l.size(); ++i)
    if (!std::isfinite(s.l[i]) || !std::isfinite(s.r[i])) return false;
  return true;
}
double peak(const std::vector<float>& v) {
  float p = 0;
  for (float x : v) p = std::max(p, std::fabs(x));
  return static_cast<double>(p);
}
bool same(const Stereo& a, const Stereo& b) { return a.l == b.l && a.r == b.r; }

void dataTests() {
  fw::ModData m;
  m.points[1] = {{0, -1, 0.5f, 0}, {0.5f, 1, 0, kLfoPointStep}};
  m.grid[1] = {8, 4};
  m.links = {{7, 0, fw::FwFocus, 0.35f, false}, {3, 1, fw::FwPinch, -0.5f, true}};
  m.keep = {"motion", "comb"};
  const fw::ModData b = fw::readMod(fw::writeMod(m));
  expect(b.points == m.points && b.grid == m.grid && b.keep == m.keep, "shapes, grids and locks come back from a saved song");
  expect(b.links.size() == 2 && b.links[0].id == 7 && b.links[1].id == 3 && b.links[1].lfo == 1 && b.links[1].param == fw::FwPinch && b.links[1].amount == -0.5f && b.links[1].up && !b.links[0].up,
         "links come back with their own ids");
  expect(fw::writeMod(b) == fw::writeMod(m), "written twice, the same text");
  const std::string later = fw::writeMod(fw::readMod(R"({"v":1,"new":{"a":[1,2]},"lfo":[{"name":"x"}],"links":[]})"));
  expect(later.find("\"new\":{\"a\":[1,2]}") != std::string::npos && later.find("\"name\":\"x\"") != std::string::npos, "what a later version wrote stays in the song");
  const fw::ModData bad = fw::readMod(R"({"links":[{"id":4,"lfo":0,"param":10,"amount":9},{"id":4,"lfo":1,"param":10},{"lfo":0,"param":)" + std::to_string(L1(fw::LfRate)) +
                                      R"(},{"lfo":9,"param":10},{"lfo":0,"param":0},{"lfo":0,"param":1e30},3],"lfo":[{"pts":[[5,"x"],7,[0.5]]},3],"keep":[1]})");
  expect(bad.links.size() == 2 && bad.links[0].amount == 1.0f && bad.links[0].id == 4 && bad.links[1].id == 5, "a double id gets a new one; an LFO's own rate, a switch and nonsense are no targets");
  expect(bad.points[0].size() == 3 && bad.points[0][0].x == 1.0f, "points are held to their range");
  for (const char* t : {"", "x", "[]", "{\"lfo\":3,\"links\":{}}"}) expect(fw::readMod(t).links.empty(), "unreadable data: no links");
  const PluginInfo* info = findPlugin("gl.furrow");
  bool ok = true;
  for (int p = 0; p < fw::FwParamCount; ++p)
    if (fw::canModulate(p) && info->params[static_cast<size_t>(p)].kind != ParamKind::Continuous) ok = false;
  expect(ok, "only knobs can be moved, no switches and no menus");
}

void depthTests() {
  const Stereo in = tone(3);
  const Sets hz = plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 2.f}, {L1(fw::LfRestart), fw::RestartFree}});
  expect(same(through(state(plain(), {}), in), through(PluginState{"gl.furrow", state(plain(), {}).params}, in)), "without links nothing changes");
  {  // Output: 36 dB from end to end, 25 % = 9 dB
    const auto d = levels(through(state(hz, {link(0, fw::FwOut, 0.25f)}), in).l);
    std::printf("# 25 %% on Output: %+.2f .. %+.2f dB\n", low(d, 100), top(d, 100));
    expect(std::fabs(top(d, 100) - 9) < 0.15 && std::fabs(low(d, 100) + 9) < 0.15, "both ways: a quarter of the knob's way up and down");
    std::vector<int> ups;
    for (size_t i = 1; i < d.size(); ++i)
      if (d[i - 1] < 0 && d[i] >= 0) ups.push_back(static_cast<int>(i));
    expect(ups.size() >= 5 && std::abs(ups[4] - ups[0] - 2000) <= 2, "2 Hz: four cycles in two seconds");
  }
  {
    const auto d = levels(through(state(hz, {link(0, fw::FwOut, 0.25f, true)}), in).l);
    expect(std::fabs(top(d, 100) - 9) < 0.15 && std::fabs(low(d, 100)) < 0.15, "up only: from the knob's value up");
    const auto e = levels(through(state(hz, {link(0, fw::FwOut, -0.25f, true)}), in).l);
    expect(std::fabs(top(e, 100)) < 0.15 && std::fabs(low(e, 100) + 9) < 0.15, "up only, turned round: down from it");
    const auto f = levels(through(state(hz, {link(0, fw::FwOut, 0.1f), link(1, fw::FwOut, 0.1f, true)}), in).l);
    expect(top(f, 100) > 5.5, "two links on one knob add up");
    const auto g = levels(through(state(hz, {link(0, fw::FwOut, 1.f)}), in).l);
    expect(std::fabs(top(g, 100) - 12) < 0.1 && std::fabs(low(g, 100) + 24) < 0.6, "the ends of the knob hold");
  }
  {
    const auto d = levels(through(state(plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 40.f}}), {link(0, fw::FwOut, 0.25f)}), in).l);
    std::printf("# at 40 Hz: %+.2f .. %+.2f dB\n", low(d, 100), top(d, 100));
    expect(top(d, 100) > 7 && low(d, 100) < -7, "the fastest rate still swings nearly all the way");
    const auto o = levels(through(state(plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfOffset), 0.5f}, {L1(fw::LfRate), 0.01f}, {L1(fw::LfPhase), 0.f}}), {link(0, fw::FwOut, 0.25f)}), tone(0.5)).l);
    expect(std::fabs(o.back() - 4.6) < 0.4, "Offset shifts the swing");
    const auto s = levels(through(state(plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 10.f}, {L1(fw::LfSmooth), 200.f}}), {link(0, fw::FwOut, 0.25f)}), in).l);
    expect(top(s, 1500) < 1.5, "Smooth takes a fast LFO back");
    const auto off = through(state(plain({{L1(fw::LfOn), 0.f}}), {link(0, fw::FwOut, 0.25f)}), in);
    expect(std::fabs(top(levels(off.l), 100)) < 0.01, "an LFO that is off moves nothing");
  }
  {  // LFO 2 on LFO 1's rate
    const auto fast = levels(through(state(plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 1.f}, {fw::lfoParam(1, fw::LfClock), 0.f}, {fw::lfoParam(1, fw::LfRate), 0.01f}, {fw::lfoParam(1, fw::LfOffset), 1.f}}),
                                           {link(0, fw::FwOut, 0.25f), link(1, L1(fw::LfRate), 0.25f)}), in).l);
    int ups = 0;
    for (size_t i = 1; i < fast.size(); ++i) ups += fast[i - 1] < 0 && fast[i] >= 0;
    std::printf("# LFO 2 on LFO 1's rate of 1 Hz, +25 %%: %d cycles in 3 s\n", ups);  // 4000^0.25 = 7.95 Hz
    expect(ups >= 22 && ups <= 25, "an LFO moves another one's rate");
  }
}

void clockTests() {
  const Stereo in = tone(2);
  const Links out = {link(0, fw::FwOut, 0.25f)};
  auto at = [&](const Sets& s, double beats, const std::vector<LfoPoint>& shape = {}) { return levels(through(state(plain(s), out, shape), in, 256, {}, beats).l); };
  {  // Song: half a bar in is half way through a cycle of a bar, wherever playing starts
    const Sets song = {{L1(fw::LfNote), 3.f}};
    const auto a = at(song, 0), b = at(song, 5);
    double far = 0;
    for (size_t i = 600; i < 1400; ++i) far = std::max(far, std::fabs(a[i] - b[i - 500]));
    std::printf("# Song, started five beats in: %.3f dB apart\n", far);
    expect(far < 0.1, "Song: the same place of the song sounds the same wherever it starts");
    expect(std::fabs(a[500] - 9) < 0.3 && std::fabs(a[1500] + 9) < 0.3, "1/1 at 120: a cycle in two seconds");
    const auto h = at({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 0.5f}}, 0), k = at({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 0.5f}}, 3);
    expect(std::fabs(h[1700] - k[200]) < 0.1, "Song with a rate in Hz: the same");
  }
  {  // a ramp down, once
    const std::vector<LfoPoint> fall = {{0, 1, 0, 0}, {0.999f, -1, 0, 0}};
    const Sets once = {{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 2.f}, {L1(fw::LfPlay), 1.f}, {L1(fw::LfRestart), fw::RestartNotes}};
    const auto d = levels(through(state(plain(once), out, fall), in, 256, [&](ProcessContext& ctx, PluginState&, ChannelAux&, int i) {
                            static NoteHitBus hits;
                            hits.count = 0;
                            if (i == 57600 / 256 * 256) hits.hits[0] = {}, hits.hits[0].note = 60, hits.hits[0].kind = NoteHitBus::Input, hits.count = 1;
                            ctx.hits = &hits;
                          }).l);
    std::printf("# once: %+.1f dB at the start, %+.1f held, %+.1f after a note, %+.1f held\n", d[8], d[1100], d[1212], d[1900]);
    expect(d[12] > 8 && std::fabs(d[700] + 9) < 0.3 && std::fabs(d[1100] + 9) < 0.3, "Once: down one time, then it holds");
    expect(d[1214] > 8 && std::fabs(d[1900] + 9) < 0.3, "a note starts it over");
  }
  {  // On hits: bursts in the sidechain-free input itself
    Stereo burst = tone(2);
    for (size_t i = 0; i < burst.l.size(); ++i)
      if (i < 48000) burst.l[i] *= 0.001f, burst.r[i] *= 0.001f;
    const std::vector<LfoPoint> fall = {{0, 1, 0, 0}, {0.999f, -1, 0, 0}};
    const auto d = levels(through(state(plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 4.f}, {L1(fw::LfPlay), 1.f}, {L1(fw::LfRestart), fw::RestartHits}}), out, fall), burst).l);
    expect(top(d, 1005) > 7 && std::fabs(d[1900] + 9) < 0.3, "On hits: a hit starts it over");
  }
}

// What a tone of 300 Hz has above 4 kHz, dB under the tone.
double above(const std::vector<float>& v, size_t from) {
  double z[8] = {}, e = 0, t = 0;
  const double k = std::exp(-2 * kPi * 4000 / kFs);
  for (size_t i = 0; i < v.size(); ++i) {
    double x = static_cast<double>(v[i]);
    if (i >= from) t = std::max(t, std::fabs(x));
    for (int p = 0; p < 4; ++p) {
      const double y = k * (z[2 * p + 1] + x - z[2 * p]);
      z[2 * p] = x, z[2 * p + 1] = y, x = y;
    }
    if (i >= from) e = std::max(e, std::fabs(x));
  }
  return 20 * std::log10(e / t + 1e-12);
}

void smoothTests() {
  const std::vector<LfoPoint> square = {{0, 1, 0, kLfoPointStep}, {0.5f, -1, 0, kLfoPointStep}};
  const Stereo in = tone(2, 300);
  const double quiet = above(through(state({}, {}), in).l, 9600);
  for (int target = 0; target < fw::FwOrder; ++target) {
    if (!fw::canModulate(target)) continue;
    const double hard = above(through(state({{fw::FwFbOn, 1.f}, {fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwLowFreq, 150.f}, {fw::FwLayers, 1.f}, {L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 5.f}}, {link(0, target, 0.2f)}, square), in).l, 9600);
    std::printf("# a square LFO on %s: %.1f dB above 4 kHz (at rest %.1f)\n", findPlugin("gl.furrow")->params[static_cast<size_t>(target)].name.c_str(), hard, quiet);
    expect(hard < -45, "a square LFO jumps without a click");
  }
  // A link made, changed and removed while the tone sounds.
  const PluginState with = state({{L1(fw::LfOffset), 1.f}, {L1(fw::LfRate), 0.01f}, {L1(fw::LfClock), 0.f}}, {link(0, fw::FwOut, 0.2f), link(0, fw::FwFocus, 0.2f)});
  const PluginState half = state({{L1(fw::LfOffset), 1.f}}, {link(0, fw::FwOut, 0.05f)});
  PluginState none = with;
  none.data.clear();
  const double made = above(through(none, in, 256, [&](ProcessContext&, PluginState& st, ChannelAux& aux, int i) {
                              if (i % 9600 != 9600 - 9600 % 256 && i != 256 * 60 && i != 256 * 120 && i != 256 * 180) return;
                              st.data = i == 256 * 60 ? with.data : i == 256 * 120 ? half.data : std::string();
                              packs::prepareAux(st, aux);
                            }).l, 9600);
  std::printf("# links made, changed and removed: %.1f dB above 4 kHz\n", made);
  expect(made < -45, "links made, changed and removed under a tone: no click");
}

void hostTests() {
  Links all;
  const PluginInfo* info = findPlugin("gl.furrow");
  std::vector<int> targets;
  for (int p = 0; p < fw::FwOrder; ++p)
    if (fw::canModulate(p)) targets.push_back(p);
  const Sets busy = {{fw::FwRate, 1.3f}, {fw::FwLayers, 2.f}, {fw::FwSpread, 0.4f}, {fw::FwStereo, 0.3f}, {fw::FwOffset, 1.2f}, {fw::FwLowOn, 1.f}, {fw::FwHighOn, 1.f}, {fw::FwFbOn, 1.f}, {fw::FwMix, 0.7f}};
  const Stereo in = noise(24000);
  const Stereo ref = through(state(busy, {}), in);
  int moved = 0;
  for (int p : targets) {
    const Stereo out = through(state(busy, {link(0, p, 0.3f)}), in);
    if (same(out, ref)) std::printf("# %s does not move\n", info->params[static_cast<size_t>(p)].name.c_str());
    else ++moved;
    all.push_back(link(static_cast<int>(all.size()) % 4, p, all.size() % 2 ? 0.4f : -0.4f, all.size() % 3 == 0));
  }
  std::printf("# %d of %zu knobs move the sound\n", moved, targets.size());
  expect(moved == static_cast<int>(targets.size()), "every knob an LFO can reach moves the sound");
  all.push_back(link(1, L1(fw::LfRate), 0.3f)), all.push_back(link(0, fw::lfoParam(1, fw::LfPhase), 0.3f)), all.push_back(link(3, fw::lfoParam(2, fw::LfOffset), 0.3f));
  for (float mode : {0.f, 1.f})
    for (float restart : {0.f, 1.f, 2.f, 3.f}) {
      Sets s = busy;
      s.push_back({fw::FwMode, mode}), s.push_back({fw::FwRestart, restart});
      for (int i = 0; i < fw::kLfos; ++i) s.push_back({fw::lfoParam(i, fw::LfRestart), restart}), s.push_back({fw::lfoParam(i, fw::LfClock), static_cast<float>(i % 2)}), s.push_back({fw::lfoParam(i, fw::LfRate), 3.f});
      const PluginState st = state(s, all);
      // The song's place must be the same number to the last bit in every block size: at 120 BPM a frame is 0.004 tick and
      // the sum rounds differently per block (seen in the last bit of a sample with glibc 2.31); here it is 1/256 tick.
      constexpr double kEven = 117.1875;
      const Stereo one = through(st, in, 24000, {}, 3, kFs, kEven);
      bool eq = true;
      for (int b : {1, 32, 333, 4096}) eq = eq && same(through(st, in, b, {}, 3, kFs, kEven), one);
      expect(eq && finite(one) && peak(one.l) < 4, "every knob moving at once: the same in every block size, finite and not loud");
    }
  {  // the ends of every range and rate, at every sample rate
    bool ok = true;
    double loud = 0;
    for (double fs : {22050.0, 44100.0, 96000.0, 192000.0})
      for (double n : {0.0, 1.0}) {
        PluginState st = state(busy, all);
        for (int i = fw::FwLfo0; i < fw::FwParamCount; ++i) st.params[static_cast<size_t>(i)] = static_cast<float>(info->params[static_cast<size_t>(i)].fromNormalized(n));
        for (int i = 0; i < fw::kLfos; ++i) st.params[static_cast<size_t>(fw::lfoParam(i, fw::LfOn))] = 1;
        const Stereo out = through(st, noise(static_cast<int>(fs / 2)), 256, {}, 0, fs);
        ok = ok && finite(out), loud = std::max(loud, peak(out.l));
      }
    std::printf("# the LFOs at the ends of their ranges: loudest %.2f from 0.25\n", loud);
    expect(ok && loud < 4, "the LFOs at the ends of their ranges: finite and not loud");
  }
  {  // every control of every LFO, with a link that leads somewhere, a hit and a note on the way
    Stereo beat = tone(0.8);
    for (size_t i = 0; i < 14400; ++i) beat.l[i] *= 0.01f, beat.r[i] *= 0.01f;
    NoteHitBus hits;
    const Tweak note = [&](ProcessContext& ctx, PluginState&, ChannelAux&, int i) {
      hits.count = i == 24064;
      hits.hits[0] = {}, hits.hits[0].note = 60, hits.hits[0].kind = NoteHitBus::Input;
      ctx.hits = &hits;
    };
    int dead = 0;
    for (int lfo = 0; lfo < fw::kLfos; ++lfo)
      for (int f = 0; f < fw::FwLfoStride; ++f) {
        const int p = fw::lfoParam(lfo, static_cast<fw::LfoField>(f));
        const ParamDesc& d = info->params[static_cast<size_t>(p)];
        const bool hz = f == fw::LfRate;
        const PluginState st = state(plain({{fw::lfoParam(lfo, fw::LfClock), hz ? 0.f : 1.f}, {fw::lfoParam(lfo, fw::LfNote), 7.f}}), {link(lfo, fw::FwOut, 0.3f)});
        const Stereo ref = through(st, beat, 256, note, 1.03);
        for (int to = 0; to <= (d.kind == ParamKind::Continuous || f == fw::LfNote ? 1 : static_cast<int>(d.max)); ++to) {
          PluginState moved = st;
          float& v = moved.params[static_cast<size_t>(p)];
          const float was = v;
          v = d.kind == ParamKind::Continuous ? static_cast<float>(d.fromNormalized(to ? 0.8 : 0.3)) : f == fw::LfNote ? was + 1 : static_cast<float>(to);
          if (v != was && same(through(moved, beat, 256, note, 1.03), ref)) ++dead, std::printf("# %s %.2f does nothing\n", d.name.c_str(), static_cast<double>(v));
        }
      }
    expect(dead == 0, "every control of every LFO changes the sound once it is linked");
  }
  {  // Auto level while the LFOs move what it goes by
    const Stereo n = noise(144000);
    auto loud = [&](const PluginState& st) {
      double e = 0;
      const Stereo o = through(st, n);
      for (size_t i = 9600; i < o.l.size(); ++i) e += static_cast<double>(o.l[i]) * static_cast<double>(o.l[i]);
      return 10 * std::log10(e / static_cast<double>(o.l.size() - 9600) / (0.0625 / 3));
    };
    const Sets hz = {{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 2.f}};
    const double rest = loud(state(hz, {})), move = loud(state(hz, {link(0, fw::FwFocus, 0.3f), link(0, fw::FwPinch, 0.3f), link(0, fw::FwSharp, 0.3f), link(0, fw::FwCount, 0.3f)}));
    std::printf("# white noise with Auto level: %.2f dB at rest, %.2f dB with Focus, Pinch, Sharpness and Notches moving\n", rest, move);
    expect(std::fabs(move - rest) < 1.5, "Auto level holds the loudness while the LFOs move the notches");
  }
  {  // in a song, on a Mixer track, through save and load
    Document d(makeEmptySong());
    d.setPatternLength(d.song().patterns[0].id, 1, 16);
    d.addClip(d.song().patterns[0].id, 0, 0);
    const ObjectId ch = d.addChannel("Keys", "gl.synth"), track = d.addMixerTrack();
    d.addNote(d.song().patterns[0].id, ch, {0, 360, 60, 100});
    d.routeChannel(ch, track);
    d.setSlotPlugin(track, 0, "gl.furrow");
    RenderOptions o;
    o.blockSize = 256;
    const AudioBuffer plainSong = renderSong(d.song(), o);
    Song moved = d.song();
    moved.mixerTrack(track)->slots[0].plugin = state({}, {link(0, fw::FwFocus, 0.3f)});
    const AudioBuffer a = renderSong(moved, o);
    expect(!a.data.empty() && a.data != plainSong.data, "in a song the engine hands the links to the effect");
    Song back;
    const bool loaded = loadProjectText(projectToText(moved), "", back);
    expect(loaded && renderSong(back, o).data == a.data, "saved and opened again: the same samples");
  }
  {  // it goes on while the effect rests
    const PluginState st = state(plain({{L1(fw::LfClock), 0.f}, {L1(fw::LfRate), 0.7f}, {L1(fw::LfRestart), fw::RestartFree}}), {link(0, fw::FwOut, 0.25f)});
    ChannelAux aux;
    packs::prepareAux(st, aux);
    ProcessContext ctx;
    ctx.sampleRate = kFs;
    auto a = createEffect("gl.furrow"), b = createEffect("gl.furrow");
    Stereo z;
    z.l.assign(48000, 0.f), z.r = z.l;
    for (int i = 0; i < 48000; i += 240) a->processAux(st, aux, ctx, z.l.data() + i, z.r.data() + i, 240);
    b->rested(st, aux, ctx, 48000);
    Stereo x = tone(0.2), y = x;
    a->processAux(st, aux, ctx, x.l.data(), x.r.data(), 9600), b->processAux(st, aux, ctx, y.l.data(), y.r.data(), 9600);
    expect(same(x, y), "after a rest the LFOs are where they would have been");
  }
}

// A long silence, in which the notches sleep: the LFOs, the motion and a note held through it are after it where they
// would have been. Beside it the same with a "silence" too quiet to hear, which keeps everything awake.
void sleepTests() {
  const Links links = {link(0, fw::FwFocus, 0.3f), link(1, fw::FwRate, 0.2f), link(1, fw::FwCount, 0.1f), link(2, fw::FwOffset, 0.2f), link(3, fw::FwSharp, -0.3f, true)};
  for (const float shift : {0.f, 1.f})
    for (const bool held : {false, true}) {
      const PluginState st = state({{fw::FwMode, shift}, {fw::FwRate, 1.3f}, {fw::FwLayers, 2.f}, {fw::FwSpread, 0.3f}, {fw::FwTrFollow, held ? 1.f : 0.f}, {fw::FwTrSource, 2.f},
                                    {L1(fw::LfClock), 1.f}, {L1(fw::LfRate), 0.77f}, {L1(fw::LfRestart), held ? static_cast<float>(fw::RestartNotes) : 0.f}}, links);
      const int sound = 24000, later = sound + 14 * 48000 + 333;
      Stereo a = noise(later + sound), b;
      for (int i = sound; i < later; ++i) a.l[static_cast<size_t>(i)] = a.r[static_cast<size_t>(i)] = 0;
      b = a;
      for (int i = sound; i < later; ++i) b.l[static_cast<size_t>(i)] = b.r[static_cast<size_t>(i)] = 1e-30f;
      NoteHitBus bus;
      const Tweak note = [&](ProcessContext& c, PluginState&, ChannelAux&, int i) {
        bus.clear();
        if (held && i == 256 * 40) bus.add(1, 17, 76, -1, NoteHitBus::Input);  // (never let go: it holds through the silence)
        c.hits = &bus;
      };
      a = through(st, a, 256, note), b = through(st, b, 256, note);
      double off = 0, loud = 0;
      bool silent = true;
      for (int i = later - 4800; i < later; ++i) silent = silent && a.l[static_cast<size_t>(i)] == 0 && a.r[static_cast<size_t>(i)] == 0;
      for (size_t i = static_cast<size_t>(later); i < a.l.size(); ++i) off = std::max(off, static_cast<double>(std::fabs(a.l[i] - b.l[i]) + std::fabs(a.r[i] - b.r[i]))), loud = std::max(loud, static_cast<double>(std::fabs(a.l[i])));
      std::printf("# %s%s: %g apart after the silence, peak %.3f\n", shift > 0 ? "Shift" : "Glide", held ? ", a note held" : "", off, loud);
      expect(silent && off == 0 && loud > 0.05, "after a silence with the LFOs running the sound is bit for bit what it is without the sleep");
    }
}

}  // namespace

int main() {
  dataTests();
  depthTests();
  clockTests();
  smoothTests();
  hostTests();
  sleepTests();
  return finish();
}
