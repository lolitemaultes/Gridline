// Gridline - K-541 Furrow: presets, Random and its locks.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include "../../src/core/Demo.h"
#include "../../src/core/PluginInfo.h"
#include "../../src/core/Presets.h"
#include "../../src/engine/Effects.h"
#include "../../src/engine/Generators.h"
#include "../../src/engine/PresetCheck.h"
#include "../../src/engine/Render.h"
#include "../../src/packs/Packs.h"
#include "../../src/packs/furrow/furrow_random.h"
#include "../Check.h"

using namespace gl;
namespace fw = gl::packs::furrow;
namespace fs = std::filesystem;

namespace {

fw::ModData dataOf(const PluginState& s) { return fw::readMod(s.data); }
bool sameLinks(const std::vector<fw::ModLink>& a, const std::vector<fw::ModLink>& b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const fw::ModLink& x, const fw::ModLink& y) {
           return x.id == y.id && x.lfo == y.lfo && x.param == y.param && x.amount == y.amount && x.up == y.up;
         });
}
std::vector<fw::ModLink> into(const fw::ModData& m, int section) {
  std::vector<fw::ModLink> out;
  for (const auto& k : m.links)
    if (fw::sectionOf(k.param) == section) out.push_back(k);
  return out;
}

// Two more sounds for the presets' level, from Gridline's demo song (bars 67 to 69): its bass alone, and its keys and
// pads alone, both without the master's effects.
struct Sound {
  const char* name;
  std::vector<float> l, r;
};
Sound demo(const char* name, const std::vector<std::string>& tracks) {
  Sound s{name, {}, {}};
  Song song;
  std::string err;
  if (!loadDemoTrack(song, &err)) return s;
  song.mixer[0].slots.clear();
  for (auto& m : song.mixer) m.muted = &m != &song.mixer[0] && std::find(tracks.begin(), tracks.end(), m.name) == tracks.end();
  RenderJob job;
  job.sampleRate = 48000;
  job.scope = RenderScope::Range, job.start = 66 * 4 * song.ppq, job.end = 69 * 4 * song.ppq;
  const RenderResult r = renderAudio(song, job);
  s.l.assign(r.audio.data.begin(), r.audio.data.begin() + static_cast<ptrdiff_t>(r.audio.frames));
  s.r.assign(r.audio.data.begin() + static_cast<ptrdiff_t>(r.audio.frames), r.audio.data.begin() + static_cast<ptrdiff_t>(2 * r.audio.frames));
  return s;
}
double changeOn(const Sound& in, const PluginState& s) {
  std::vector<float> l = in.l, r = in.r;
  const auto fx = createEffect(s.type);
  ChannelAux aux;
  packs::prepareAux(s, aux);
  ProcessContext c;
  c.sampleRate = 48000, c.tempo = 174, c.playing = true;
  for (size_t i = 0; i + 256 <= l.size(); i += 256) c.tick = static_cast<double>(i) / 48000 * 2.9 * c.ppq, fx->processAux(s, aux, c, &l[i], &r[i], 256);
  return presetcheck::integratedLufs(l, r, 48000) - presetcheck::integratedLufs(in.l, in.r, 48000);
}

void presetTests(const PluginInfo& info) {
  std::set<std::string> names;
  for (const auto& p : info.presets) names.insert(p.name);
  expect(info.presets.size() == 6 && names.size() == 6, "six presets, each with a name of its own");
  bool whole = true;
  for (size_t i = 0; i < info.presets.size(); ++i) {
    const PluginState s = presetState(info, i);
    const fw::ModData m = dataOf(s);
    PluginState n = s;
    normalizePluginState(n);
    whole = whole && n == s && fw::writeMod(m) == s.data && !info.presets[i].data.empty();
    for (const auto& k : m.links) whole = whole && fw::canLink(k.lfo, k.param);
  }
  expect(whole, "a preset is whole: in range, with its own LFO data, which reads and writes back the same");
  PluginState now = presetState(info, 0);
  expect(presetStateKeepingData(info, 1, now.data).data == info.presets[1].data, "a preset brings its LFOs: those there are do not stay");
  const Sound bass = demo("bass", {"Reese", "Bass Bus"}), keys = demo("keys", {"Haze Pad", "Air Pad", "Felt Keys", "Graphite Mallet", "Felt Pluck", "Music Bus", "Hall", "Echo", "Space"});
  expect(bass.l.size() > 150000 && keys.l.size() > 150000 && presetcheck::integratedLufs(bass.l, bass.r, 48000) > -40 && presetcheck::integratedLufs(keys.l, keys.r, 48000) > -40, "the demo song's bass and its keys are there");
  for (const auto& r : presetcheck::checkPlugin(info)) {
    std::printf("# %-13s %6.1f LUFS, %+.1f dB against the input, true peak %.1f dB\n", r.preset.c_str(), r.lufs, r.deltaLu, r.truePeakDb);
    for (const auto& f : r.fails) std::printf("#   %s\n", f.c_str());
    expect(r.fails.empty() && r.skipped.empty() && std::fabs(r.deltaLu) <= 1, (r.preset + ": finite, no overs, within 1 dB of its input").c_str());
    const double onBass = changeOn(bass, presetState(info, static_cast<size_t>(r.index))), onKeys = changeOn(keys, presetState(info, static_cast<size_t>(r.index))), mean = (r.deltaLu + onBass + onKeys) / 3;
    std::printf("#   on bass %+.1f dB, on keys %+.1f dB: %+.1f dB in the middle of the three\n", onBass, onKeys, mean);
    expect(std::fabs(mean) <= 1, (r.preset + ": over the check's mix, a bass and keys it stays within 1 dB on average").c_str());
  }
}

void lockTests(const PluginInfo& info) {
  PluginState s = presetState(info, 0);
  fw::ModData m = dataOf(s);
  fw::setLocked(m, fw::SecMotion, true), fw::setLocked(m, fw::SecEq, true), fw::setLocked(m, fw::SecEq, true);
  s.data = fw::writeMod(m);
  expect(dataOf(s).keep == std::vector<std::string>({"motion", "eq"}), "a lock is kept once, by its section's name");
  PluginState next = presetStateKeepingData(info, 2, s.data);
  keepViewState(info, s, next);
  expect(next.params == presetState(info, 2).params && sameLinks(dataOf(next).links, dataOf(presetState(info, 2)).links) && dataOf(next).keep == m.keep,
         "a preset loads all of its values, locked or not, and the locks stay");
  const fs::path dir = fs::temp_directory_path() / "gl_furrow_locks";
  fs::remove_all(dir);
  PluginState back;
  const bool ok = savePresetFile((dir / "a.json").string(), s) && loadPreset((dir / "a.json").string(), info.type, back);
  expect(ok && dataOf(back).keep.empty() && sameLinks(dataOf(back).links, m.links) && back.params == s.params, "a preset file has the values and the links, not the locks");
  PluginState from = defaultPluginState(info.type);
  back.data = loadedPresetData(info, back.data, from.data);
  keepViewState(info, from, back);
  expect(dataOf(back).keep.empty(), "loading it brings no lock where there was none");
  fs::remove_all(dir);
}

void randomTests(const PluginInfo& info) {
  // Every parameter but the trigger's belongs to one section; the order of the effects to all four.
  int loose = 0;
  for (int k = 0; k < fw::FwParamCount; ++k) loose += fw::sectionOf(k) == fw::SecNone;
  expect(loose == 1 + fw::FwTrFollow - fw::FwTrSource + 1, "every knob has a section, but for the trigger's and the order of the effects");
  int bad = 0, moved = 0, still = 0, unsafe = 0, many = 0, trigger = 0;
  std::array<int, fw::kSections> live{};
  for (uint32_t seed = 0; seed < 1000; ++seed) {
    PluginState s = presetState(info, seed % info.presets.size());
    s.params[fw::FwTrSens] = 0.8f;
    fw::ModData m = dataOf(s);
    m.links.push_back({9, 3, fw::FwDrDrive, 0.3f, true});
    m.links.push_back({10, 0, fw::lfoParam(2, fw::LfRate), 0.2f, false});
    fw::Dice d(seed ^ 0x5a5a);
    for (int k = 0; k < fw::kSections; ++k) fw::setLocked(m, k, d.one(0.5));
    s.data = fw::writeMod(m);
    const PluginState was = s;
    if (!fw::randomise(s, seed)) {
      ++still;
      continue;
    }
    const fw::ModData n = dataOf(s);
    PluginState again = was, clean = s;
    fw::randomise(again, seed);
    normalizePluginState(clean);
    bad += !(again == s) || !(clean == s) || n.keep != m.keep || fw::writeMod(n) != s.data;
    for (int k = 0; k < fw::FwParamCount; ++k) {
      const bool same = s.params[static_cast<size_t>(k)] == was.params[static_cast<size_t>(k)];
      const int at = fw::sectionOf(k);
      if (at < fw::kSections && fw::locked(m, at)) moved += !same;
      else if (at < fw::kSections) live[static_cast<size_t>(at)] += !same;
      else if (k != fw::FwOrder) trigger += !same;
    }
    for (int k = 0; k < fw::kSections; ++k)
      if (fw::locked(m, k)) moved += !sameLinks(into(m, k), into(n, k));
    if (fw::locked(m, fw::SecLfos)) moved += n.points != m.points || n.grid != m.grid;
    if (!fw::locked(m, fw::SecFeedback)) unsafe += s.params[fw::FwFbClip] < 0.5f || s.params[fw::FwFbAmount] > 0.75f;
    if (!fw::locked(m, fw::SecOutput)) unsafe += s.params[fw::FwAuto] < 0.5f || s.params[fw::FwOut] != 0;
    const auto on = [&](int sec, int k) { return !fw::locked(m, sec) && s.params[static_cast<size_t>(k)] >= 0.5f; };
    many += on(fw::SecFilter, fw::FwFiOn) + on(fw::SecDrive, fw::FwDrOn) + on(fw::SecSpan, fw::FwSpOn) + on(fw::SecEq, fw::FwEqOn) > 2;
  }
  std::printf("# 1000 seeds, %d with every section locked\n", still);
  expect(moved == 0, "1000 times Random never moves a locked section: its knobs, its shapes, the links to its knobs");
  expect(*std::min_element(live.begin(), live.end()) > 300, "and moves every section that is not locked");
  expect(bad == 0, "the same seed gives the same sound, in range, with the locks as they were");
  expect(unsafe == 0 && many == 0 && trigger == 0, "Auto level and the soft clip stay on, at most two effects come on, the trigger stays as set");
  PluginState s = presetState(info, 3);
  fw::ModData m = dataOf(s);
  for (int k = 0; k < fw::kSections; ++k) fw::setLocked(m, k, true);
  s.data = fw::writeMod(m);
  const PluginState was = s;
  expect(!fw::randomise(s, 7) && s == was, "with every section locked Random does nothing, and says so to its caller");
}

// Random pressed a hundred times under a chord that sounds on: what is left of each press above 4 kHz, beside what the
// sounds before and after it have there themselves, and how the level goes from the one to the other.
void soundTests(const PluginInfo& info) {
  constexpr double kFs = 48000;
  constexpr int kBlock = 256, kEvery = 24064, kPresses = 100;  // half a second each, a whole number of blocks
  const int n = kEvery * (kPresses + 1);
  std::vector<float> L(static_cast<size_t>(n)), R;
  for (int i = 0; i < n; ++i)
    for (const double f : {110.0, 164.81, 220.0, 261.63, 329.63}) L[static_cast<size_t>(i)] += static_cast<float>(0.08 * std::sin(2 * 3.14159265358979 * f * i / kFs));
  R = L;
  const std::vector<float> chord = L;
  PluginState st = presetState(info, 0);
  auto fx = createEffect(info.type);
  {
    ChannelAux aux;
    packs::prepareAux(st, aux);
    ProcessContext ctx;
    ctx.sampleRate = kFs, ctx.tempo = 120;
    for (int i = 0; i < n; i += kBlock) {
      if (i > 0 && i % kEvery == 0) {
        fw::randomise(st, static_cast<uint32_t>(i / kEvery));
        packs::prepareAux(st, aux);
      }
      fx->processAux(st, aux, ctx, L.data() + i, R.data() + i, std::min(kBlock, n - i));
    }
  }
  std::vector<double> high(static_cast<size_t>(n));
  {  // four one-pole high passes at 4 kHz, twice over
    double x1[4] = {}, y1[4] = {};
    const double a = std::exp(-2 * 3.14159265358979 * 4000 / kFs);
    for (int i = 0; i < n; ++i) {
      double x = static_cast<double>(L[static_cast<size_t>(i)]);
      for (int k = 0; k < 4; ++k) {
        const double y = a * (y1[k] + x - x1[k]);
        x1[k] = x, y1[k] = y, x = y;
      }
      high[static_cast<size_t>(i)] = x;
    }
  }
  const auto loudest = [&](int from, int to) {
    double most = 0;
    for (int i = from; i < to; ++i) most = std::max(most, std::fabs(high[static_cast<size_t>(i)]));
    return 20 * std::log10(most + 1e-9);
  };
  const auto levelOf = [](const std::vector<float>& v, int from, int len) {
    double e = 0;
    for (int i = from; i < from + len; ++i) e += static_cast<double>(v[static_cast<size_t>(i)]) * static_cast<double>(v[static_cast<size_t>(i)]);
    return 10 * std::log10(e / len + 1e-12);
  };
  const auto level = [&](int from, int len) { return levelOf(L, from, len); };
  double dry = -300;  // the chord itself at its loudest
  for (int i = 0; i + 960 <= kEvery; i += 240) dry = std::max(dry, levelOf(chord, i, 960));
  double click = -300, burst = -300, step = 0, peak = 0;
  int clickAt = 0, burstAt = 0, stepAt = 0;
  for (int k = 1; k <= kPresses; ++k) {
    const int at = k * kEvery;
    const double own = std::max(loudest(at - kEvery / 2, at), loudest(at + kEvery / 2, at + kEvery)), here = loudest(at, at + 4800);
    if (here > own + 6 && here > click) click = here, clickAt = k;
    double before = -300, after = -300, most = -300;  // the loudest 20 ms
    for (int i = at - kEvery / 2; i + 960 <= at; i += 480) before = std::max(before, level(i, 960));
    for (int i = at + kEvery / 2; i + 960 <= at + kEvery; i += 480) after = std::max(after, level(i, 960));
    for (int i = at; i < at + 9600; i += 240) most = std::max(most, level(i, 960));
    const double over = most - std::max({before, after, dry});
    if (over > burst) burst = over, burstAt = k;
    if (std::fabs(after - before) > step) step = std::fabs(after - before), stepAt = k;
  }
  for (float v : L) peak = std::max(peak, static_cast<double>(std::fabs(v)));
  std::printf("# %d presses: clicks at most %.1f dB (press %d), bursts %.1f dB over both sounds and the chord (%d), level from one to the next at most %.1f dB (%d), peak %.2f\n", kPresses, click, clickAt, burst,
              burstAt, step, stepAt, peak);
  expect(click < -45, "Random under a chord: no click");
  expect(burst < 3 && peak < 1, "nor a burst much louder than both sounds and the chord");
  expect(step < 9, "and no sound that takes most of the chord away");
}

}  // namespace

int main() {
  const PluginInfo* info = findPlugin("gl.furrow");
  expect(info != nullptr, "Furrow is there");
  if (!info) return finish();
  presetTests(*info), lockTests(*info), randomTests(*info), soundTests(*info);
  return finish();
}
