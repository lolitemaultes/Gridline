// Gridline — Mix check. See MixCheck.h.
#include "MixCheck.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <set>
#include "../core/Automation.h"
#include "../core/Meter.h"
#include "../core/PluginInfo.h"
#include "../core/PluginParams.h"
#include "../packs/spacefx/spacefx.h"
#include "../packs/spectral/spectral.h"
#include "Effects.h"
#include "Freeze.h"
#include "Loudness.h"
#include "PresetCheck.h"

namespace gl::mixcheck {

namespace {

constexpr float kSilent = 1e-4f;

float param(const PluginState& p, int index, float fallback) {
  return index >= 0 && static_cast<size_t>(index) < p.params.size() ? p.params[static_cast<size_t>(index)] : fallback;
}

double db(double energy) { return energy > 1e-20 ? 10.0 * std::log10(energy) : -200.0; }
double energyOf(double dB) { return std::pow(10.0, dB / 10.0); }

bool wetOnly(const EffectSlot& e) {
  if (!e.enabled || e.mix < 1.0f) return false;
  if (e.plugin.type == "gl.reverb") {
    const bool full = param(e.plugin, pp::RvbModel, 0) >= 1.5f;
    return param(e.plugin, full ? pp::RvbFDry : pp::RvbDry, 1) < kSilent;
  }
  if (e.plugin.type == "gl.convolver") {
    const float source = param(e.plugin, packs::spacefx::CvSource, 0);
    if (source == static_cast<float>(packs::spacefx::SrcFile) || source == static_cast<float>(packs::spacefx::SrcCabinet)) return false;
    return param(e.plugin, packs::spacefx::CvDry, 1) < kSilent;
  }
  if (e.plugin.type == "gl.hall") {
    namespace fx = packs::spacefx;
    return param(e.plugin, fx::HvOn, 1) >= 0.5f && param(e.plugin, fx::HvDry, 0) <= -59.9f;  // (-60 dB: off)
  }
  return false;
}

// A reverb that is heard in the slot, dry sound or not.
bool reverbs(const EffectSlot& e) {
  if (!e.enabled || e.mix <= 0) return false;
  namespace fx = packs::spacefx;
  if (e.plugin.type == "gl.reverb") return param(e.plugin, param(e.plugin, pp::RvbModel, 0) >= 1.5f ? pp::RvbFWet : pp::RvbWet, 1) > kSilent;
  if (e.plugin.type == "gl.hall") return param(e.plugin, fx::HvOn, 1) >= 0.5f && param(e.plugin, fx::HvWet, 0) > -59.9f;
  if (e.plugin.type == "gl.convolver") {
    const float source = param(e.plugin, fx::CvSource, 0);
    return source != static_cast<float>(fx::SrcFile) && source != static_cast<float>(fx::SrcCabinet) && param(e.plugin, fx::CvWet, 1) > kSilent;
  }
  return false;
}

// Second-order high / low pass (transposed direct form II).
struct Pass {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  Pass(bool high, double hz, double q, double sr) {
    const double w = 2 * 3.14159265358979323846 * std::min(hz, sr * 0.45) / sr, c = std::cos(w), al = std::sin(w) / (2 * q), a0 = 1 + al;
    b0 = (high ? 1 + c : 1 - c) / 2 / a0, b1 = (high ? -(1 + c) : 1 - c) / a0, b2 = b0;
    a1 = -2 * c / a0, a2 = (1 - al) / a0;
  }
  double run(double x) {
    const double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};
constexpr double kQ1 = 0.54119610, kQ2 = 1.30656296;  // a fourth-order Butterworth as two sections

double bandEnergy(const std::vector<float>& x, size_t from, double lo, double hi, double sr) {
  Pass h1(true, lo, kQ1, sr), h2(true, lo, kQ2, sr), l1(false, hi, kQ1, sr), l2(false, hi, kQ2, sr);
  double sum = 0;
  for (size_t i = 0; i < x.size(); ++i) {
    const double y = l2.run(l1.run(h2.run(h1.run(x[i]))));
    if (i >= from) sum += y * y;
  }
  return sum;
}

// The song's bar (0-based, from the render's start) at `seconds` into the render; an end on a bar line belongs to the
// bar before it.
int barAt(const Song& song, Tick start, double seconds, bool end = false) {
  TempoMap tempo;
  tempo.build(song);
  const MeterMap meter(song);
  const double t = tempo.secondsAt(static_cast<double>(start)) + seconds + (end ? -1e-6 : 1e-6);
  int bar = 0;
  for (Tick at = meter.barStartAt(start), next = meter.nextBar(at); next > at && tempo.secondsAt(static_cast<double>(next)) < t; at = next, next = meter.nextBar(at)) ++bar;
  return bar;
}

bool reverbReturn(const MixerTrack& m) {
  return !m.disabled && std::any_of(m.slots.begin(), m.slots.end(), wetOnly);
}

bool widens(const EffectSlot& e) {
  if (!e.enabled || e.mix <= 0) return false;
  const PluginState& p = e.plugin;
  if (p.type == "gl.stereo") {
    if (param(p, pp::StClassic, 1) >= 0.5f) return param(p, pp::StSep, 0) < -kSilent || std::fabs(param(p, pp::StPhaseK, 0)) > kSilent;
    const float invert = param(p, pp::StInvert, 0);
    return param(p, pp::StWidth, 1) > 1 + kSilent || std::fabs(param(p, pp::StHaas, 0)) > kSilent || std::fabs(param(p, pp::StDephase, 0)) > kSilent ||
           (invert > 0.5f && invert < 2.5f);
  }
  if (p.type == "gl.spread") {
    namespace sp = packs::spectral;
    const float invert = param(p, sp::SrInvert, 0);
    return param(p, sp::SrEnabled, 1) >= 0.5f && (param(p, sp::SrSpread, 0.5f) > kSilent || param(p, sp::SrSeparation, 0) > kSilent ||
                                                 std::fabs(param(p, sp::SrOffset, 0)) > kSilent || (invert > 0.5f && invert < 2.5f));
  }
  return false;
}

double meanLevel(const std::vector<Bar>& bars, int first, int last) {
  double sum = 0;
  int n = 0;
  for (int i = std::max(0, first); i <= last && i < static_cast<int>(bars.size()); ++i) sum += energyOf(bars[static_cast<size_t>(i)].level), ++n;
  return n ? db(sum / n) : -200.0;
}

// The loss over bars [first, last]: their energies added up, both ways.
double lossOver(const std::vector<Bar>& bars, int first, int last) {
  double stereo = 0, mono = 0;
  for (int i = first; i <= last; ++i) {
    const Bar& b = bars[static_cast<size_t>(i)];
    const double e = energyOf(b.level);
    stereo += e, mono += e * energyOf(-b.monoLoss);
  }
  return stereo > 0 && mono > 0 ? std::clamp(db(stereo / mono), 0.0, kMaxMonoLoss) : 0.0;
}

}  // namespace

bool isReverbReturn(const MixerTrack& m) { return reverbReturn(m); }

std::string keyOf(const Finding& f, const std::vector<Bar>& bars) {
  if (f.kind == Kind::ReverbOnly) return "reverb/" + std::to_string(f.track);
  if (f.kind == Kind::LowBoosts) return "lows/" + std::to_string(f.track);
  if (f.kind == Kind::NoPath) return "nopath/" + std::to_string(f.track);
  if (f.kind == Kind::Buried) return "buried/" + std::to_string(f.track);
  if (f.kind == Kind::TrackMono) return "trackmono/" + std::to_string(f.track);
  if (f.kind == Kind::Peaks) return "peaks";
  if (f.kind == Kind::Between) return "between";
  if (f.kind == Kind::Squashed) return "squashed";
  if (f.kind == Kind::WideBass) return "widebass";
  if (f.kind == Kind::StartSilence) return "start";
  if (f.kind == Kind::Side) return f.amount > 0 ? "side/left" : "side/right";
  if (f.kind == Kind::Rumble) return "rumble";
  if (f.kind == Kind::TwoReverbs || f.kind == Kind::Doubled) {
    uint64_t h = 1469598103934665603ull;
    for (ObjectId t : f.tracks) h = (h ^ static_cast<uint64_t>(t)) * 1099511628211ull;
    if (f.kind == Kind::Doubled) h = (h ^ static_cast<uint64_t>(f.reverb)) * 1099511628211ull;
    return (f.kind == Kind::Doubled ? "doubled/" : "reverbs/") + std::to_string(h);
  }
  if (f.kind == Kind::EndSilence) return "end";
  const std::string side = (f.amount > 0 ? "/more/" : "/less/") + std::to_string(f.reference);
  if (f.kind == Kind::RefTone) return "reference/tone/" + std::to_string(f.tone) + side;
  if (f.kind == Kind::RefLoudness) return "reference/loudness" + side;
  if (f.kind == Kind::RefRange) return "reference/range" + side;
  const std::string kind = f.kind == Kind::MonoLoss ? "mono" : f.kind == Kind::Dull ? "dull" : "drop";
  const size_t i = static_cast<size_t>(std::max(0, f.firstBar));
  return f.wholeSong || i >= bars.size() ? kind : kind + "/" + std::to_string(bars[i].start);
}

namespace {

int valueOf(const PluginState& p, int k, int otherwise) {
  return k >= 0 && static_cast<size_t>(k) < p.params.size() ? static_cast<int>(std::lround(p.params[static_cast<size_t>(k)])) : otherwise;
}

// Tracks an effect or instrument somewhere listens to (PluginInfo::sideInParam).
std::set<ObjectId> listenedTo(const Song& song) {
  std::set<ObjectId> out;
  const auto look = [&](const PluginState& p, int host) {
    const PluginInfo* info = findPlugin(p.type);
    if (!info || info->sideInParam < 0 || host < 0) return;
    if (const int from = flRouteInput(song, host, valueOf(p, info->sideInParam, -1)); from >= 0) out.insert(song.mixer[static_cast<size_t>(from)].id);
  };
  for (size_t i = 0; i < song.mixer.size(); ++i)
    for (const EffectSlot& e : song.mixer[i].slots)
      if (e.enabled && !song.mixer[i].disabled) look(e.plugin, static_cast<int>(i));
  for (const Channel& c : song.channels) look(c.plugin, song.mixerIndex(c.mixerTrack));
  return out;
}

}  // namespace

std::set<ObjectId> effectSends(const Song& song) {
  std::set<ObjectId> out;
  std::set<int> returns;
  const auto each = [&](const auto& of) {
    for (size_t i = 0; i < song.mixer.size(); ++i)
      for (const EffectSlot& e : song.mixer[i].slots)
        if (e.enabled && !e.plugin.type.empty() && !song.mixer[i].disabled) of(static_cast<int>(i), e.plugin);
  };
  each([&](int, const PluginState& p) {
    if (p.type == "gl.busreturn") returns.insert(valueOf(p, 0, 0));
  });
  each([&](int i, const PluginState& p) {
    const ObjectId id = song.mixer[static_cast<size_t>(i)].id;
    if (p.type == "gl.bussend") {
      if (returns.count(valueOf(p, 0, 0))) out.insert(id);
      return;
    }
    const PluginInfo* info = findPlugin(p.type);
    if (!info) return;
    const bool routed = info->routeModeParam == kRouteIndexAlways || (info->routeModeParam >= 0 && valueOf(p, info->routeModeParam, 0) >= 1);
    const auto leads = [&](int k, int otherwise) {
      const int v = valueOf(p, k, otherwise), to = routed ? flRouteOutput(song, i, v) : v;
      return to >= 0 && static_cast<size_t>(to) < song.mixer.size() && to != i;
    };
    if (p.type == "gl.send" ? leads(0, 0) : std::any_of(info->sendParams.begin(), info->sendParams.end(), [&](int k) { return leads(k, -1); })) out.insert(id);
  });
  return out;
}

std::vector<Finding> reverbOnlyTracks(const Song& song) {
  std::vector<Finding> out;
  if (song.mixer.empty()) return out;
  const std::vector<ObjectId> used = usedInserts(song);
  const std::set<ObjectId> carries(used.begin(), used.end());
  const std::set<ObjectId> elsewhere = effectSends(song);
  for (size_t i = 1; i < song.mixer.size(); ++i) {
    const MixerTrack& m = song.mixer[i];
    if (m.muted || !carries.count(m.id) || reverbReturn(m)) continue;
    Finding f;
    bool direct = elsewhere.count(m.id) > 0;
    for (const Send& s : m.sends) {
      if (s.sidechain || s.level <= 0) continue;
      const auto to = std::find_if(song.mixer.begin(), song.mixer.end(), [&](const MixerTrack& t) { return t.id == s.to; });
      if (to == song.mixer.end()) continue;
      if (to != song.mixer.begin() && reverbReturn(*to)) {
        if (f.reverb == kNoId && !to->muted) f.reverb = to->id;
      } else {
        direct = true;
      }
    }
    if (direct || f.reverb == kNoId) continue;
    f.kind = Kind::ReverbOnly;
    f.track = m.id;
    f.causes.push_back({m.id, -1});
    out.push_back(f);
  }
  return out;
}

std::vector<Finding> noPath(const Song& song) {
  std::vector<Finding> out;
  const std::vector<ObjectId> used = usedInserts(song);
  const std::set<ObjectId> carries(used.begin(), used.end());
  const std::set<ObjectId> elsewhere = effectSends(song), heardBy = listenedTo(song);
  for (size_t i = 1; i < song.mixer.size(); ++i) {
    const MixerTrack& m = song.mixer[i];
    if (m.muted || !carries.count(m.id) || elsewhere.count(m.id) || heardBy.count(m.id)) continue;
    // (a track that only drives a sidechain is silent on purpose)
    if (std::any_of(m.sends.begin(), m.sends.end(), [&](const Send& s) {
          return s.sidechain || (s.level > 0 && std::any_of(song.mixer.begin(), song.mixer.end(), [&](const MixerTrack& t) { return t.id == s.to; }));
        }))
      continue;
    Finding f;
    f.kind = Kind::NoPath;
    f.track = m.id;
    f.causes.push_back({m.id, -1});
    out.push_back(f);
  }
  return out;
}

std::vector<Finding> doubled(const Song& song) {
  std::vector<Finding> out;
  if (song.mixer.empty()) return out;
  const std::vector<ObjectId> used = usedInserts(song);
  const std::set<ObjectId> carries(used.begin(), used.end());
  const ObjectId master = song.mixer[0].id;
  const auto sendsTo = [](const MixerTrack& m, ObjectId to) {
    return std::any_of(m.sends.begin(), m.sends.end(), [&](const Send& s) { return !s.sidechain && s.level > 0 && s.to == to; });
  };
  for (size_t g = 1; g < song.mixer.size(); ++g) {
    const MixerTrack& group = song.mixer[g];
    if (group.muted || reverbReturn(group) ||
        std::any_of(song.channels.begin(), song.channels.end(), [&](const Channel& c) { return c.mixerTrack == group.id; }) ||
        !sendsTo(group, master))
      continue;
    Finding f;
    int only = 0;  // tracks heard through it alone: it is a group, not an effect beside the dry sound
    for (size_t i = 1; i < song.mixer.size(); ++i) {
      const MixerTrack& m = song.mixer[i];
      if (i == g || m.muted || !carries.count(m.id) || !sendsTo(m, group.id)) continue;
      if (!sendsTo(m, master)) ++only;
      else f.tracks.push_back(m.id), f.causes.push_back({m.id, -1});
    }
    if (f.tracks.empty() || only < 2 || only < static_cast<int>(f.tracks.size())) continue;
    f.kind = Kind::Doubled;
    f.track = f.tracks.front();
    f.reverb = group.id;
    out.push_back(f);
  }
  return out;
}

std::vector<Finding> twoReverbs(const Song& song) {
  Finding f;
  f.kind = Kind::TwoReverbs;
  const std::vector<ObjectId> used = usedInserts(song);
  const std::set<ObjectId> carries(used.begin(), used.end());
  for (size_t i = 1; i < song.mixer.size(); ++i) {
    const MixerTrack& m = song.mixer[i];
    if (m.muted || m.disabled || !carries.count(m.id) || reverbReturn(m)) continue;
    const auto own = std::find_if(m.slots.begin(), m.slots.end(), reverbs);
    if (own == m.slots.end()) continue;
    for (const Send& s : m.sends) {
      if (s.sidechain || s.level <= 0) continue;
      const auto to = std::find_if(song.mixer.begin() + 1, song.mixer.end(), [&](const MixerTrack& t) { return t.id == s.to; });
      if (to == song.mixer.end() || to->muted || !reverbReturn(*to)) continue;
      if (f.reverb == kNoId) f.reverb = to->id;
      f.tracks.push_back(m.id);
      f.causes.push_back({m.id, static_cast<int>(own - m.slots.begin()), own->uid});
      break;
    }
  }
  if (f.tracks.empty()) return {};
  f.track = f.tracks.front();
  return {f};
}

double lowBoost(const EffectSlot& e) {
  if (!e.enabled || e.mix <= 0) return 0;
  const PluginInfo* info = findPlugin(e.plugin.type);
  if (!info || e.plugin.type.rfind("gl.", 0) != 0 || (info->category != "Filter" && info->category != "Dynamics")) return 0;
  const auto fx = createEffect(e.plugin.type);
  if (!fx) return 0;
  constexpr int kRate = 48000, kBlock = 256;
  std::vector<float> in(static_cast<size_t>(kRate) * 3 / 2 / kBlock * kBlock);
  uint32_t seed = 0x2545F491u;
  double b0 = 0, b1 = 0, b2 = 0;  // white noise filtered to pink
  for (float& x : in) {
    seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
    const double w = static_cast<double>(seed) / 4294967296.0 * 2 - 1;
    b0 = 0.99765 * b0 + w * 0.0990460, b1 = 0.96300 * b1 + w * 0.2965164, b2 = 0.57000 * b2 + w * 1.0526913;
    x = static_cast<float>(0.05 * (b0 + b1 + b2 + w * 0.1848));
  }
  std::vector<float> L = in, R = in;
  ProcessContext ctx;
  ctx.sampleRate = kRate, ctx.tempo = 120, ctx.offline = true;
  for (size_t i = 0; i < L.size(); i += kBlock) fx->processAux(e.plugin, ChannelAux{}, ctx, &L[i], &R[i], kBlock);
  const size_t from = kRate / 2;
  const auto gain = [&](double lo, double hi) { return db(bandEnergy(L, from, lo, hi, kRate)) - db(bandEnergy(in, from, lo, hi, kRate)); };
  const double low = gain(40, 150), raised = std::min(low, low - gain(300, 3000));
  return std::isfinite(raised) && raised > 0 ? raised * std::min(1.0f, e.mix) : 0;
}

std::vector<Finding> lowBoosts(const Song& song, const Limits& limits) {
  std::vector<Finding> out;
  const std::vector<ObjectId> used = usedInserts(song);
  const std::set<ObjectId> carries(used.begin(), used.end());
  for (size_t i = 0; i < song.mixer.size(); ++i) {
    const MixerTrack& m = song.mixer[i];
    if (m.muted || m.disabled || (i > 0 && !carries.count(m.id))) continue;
    if (std::count_if(m.slots.begin(), m.slots.end(), [](const EffectSlot& e) { return e.enabled && !e.plugin.type.empty(); }) < limits.boosts) continue;
    Finding f;
    f.kind = Kind::LowBoosts;
    f.track = m.id;
    for (size_t k = 0; k < m.slots.size(); ++k) {
      const double d = lowBoost(m.slots[k]);
      if (d >= limits.boostDb) f.causes.push_back({m.id, static_cast<int>(k), m.slots[k].uid}), f.amount += d;
    }
    if (static_cast<int>(f.causes.size()) >= limits.boosts) out.push_back(f);
  }
  return out;
}

std::vector<Place> wideners(const Song& song) {
  std::vector<Place> out;
  for (const MixerTrack& m : song.mixer) {
    if (m.muted || m.disabled) continue;
    for (size_t k = 0; k < m.slots.size(); ++k)
      if (widens(m.slots[k])) out.push_back({m.id, static_cast<int>(k), m.slots[k].uid});
    if (m.stereoSep > kSilent) out.push_back({m.id, -1});
  }
  return out;
}

std::vector<Bar> measureBars(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start) {
  std::vector<Bar> bars;
  if (audio.channels < 1 || audio.frames == 0 || sampleRate <= 0) return bars;
  TempoMap tempo;
  tempo.build(song);
  const MeterMap meter(song);
  AudioBuffer mono(1, audio.frames);
  const size_t right = audio.channels > 1 ? 1 : 0;
  for (size_t i = 0; i < audio.frames; ++i) mono.at(0, i) = 0.5f * (audio.at(0, i) + audio.at(right, i));
  const size_t block = std::max<size_t>(1, static_cast<size_t>(sampleRate) / 100);  // 10 ms
  const std::vector<double> both = weightedBlocks(audio, sampleRate, block), one = weightedBlocks(mono, sampleRate, block);
  std::vector<double> bright(both.size(), 0.0);
  for (size_t c = 0; c <= right; ++c) {
    Pass h1(true, kHighsHz, kQ1, sampleRate), h2(true, kHighsHz, kQ2, sampleRate);
    for (size_t b = 0; b < bright.size(); ++b)
      for (size_t i = b * block; i < (b + 1) * block; ++i) {
        const double y = h2.run(h1.run(audio.at(c, i)));
        bright[b] += y * y / static_cast<double>(block);
      }
  }
  const double t0 = tempo.secondsAt(static_cast<double>(start));
  const auto blockAt = [&](Tick t) { return (tempo.secondsAt(static_cast<double>(t)) - t0) * sampleRate / static_cast<double>(block); };
  for (Tick at = meter.barStartAt(start);;) {
    const Tick next = meter.nextBar(at);
    if (next <= at) break;
    const double a = std::max(0.0, blockAt(at)), e = blockAt(next), end = std::min(e, static_cast<double>(both.size()));
    if (end - a < 0.5 * (e - a)) break;
    double stereo = 0, sum = 0, highs = 0;
    size_t n = 0;
    for (size_t b = static_cast<size_t>(std::llround(a)); b < static_cast<size_t>(std::llround(end)) && b < both.size(); ++b) stereo += both[b], sum += one[b], highs += bright[b], ++n;
    Bar bar;
    bar.start = at, bar.end = next;
    if (n) {
      bar.level = std::max(-144.0, -0.691 + db(stereo / static_cast<double>(n)));
      bar.highs = std::max(-144.0, db(highs / static_cast<double>(n)));
      bar.monoLoss = bar.level > -100 ? std::clamp(db(stereo) - db(sum), 0.0, kMaxMonoLoss) : 0.0;
    }
    bars.push_back(bar);
    at = next;
  }
  return bars;
}

std::vector<Finding> drops(const std::vector<Bar>& bars, double songLoudness, const Limits& limits) {
  std::vector<Finding> out;
  const int n = static_cast<int>(bars.size());
  for (int i = 2; i < n; ++i) {
    const double before = meanLevel(bars, i - 2, i - 1);
    if (before < songLoudness - limits.quietDb || before - bars[static_cast<size_t>(i)].level < limits.dropDb) continue;
    int j = i;
    while (j < n && before - bars[static_cast<size_t>(j)].level > limits.dropBackDb) ++j;
    if (j == n || j - i > limits.dropBars) {  // a quieter part (or the song's end): the next bars are measured against it
      ++i;
      continue;
    }
    const double amount = before - meanLevel(bars, i, j - 1);
    if (amount >= limits.dropDb) {
      Finding f;
      f.kind = Kind::Drop;
      f.wholeSong = false;
      f.firstBar = i, f.lastBar = j - 1;
      f.amount = amount;
      out.push_back(f);
    }
    i = j;
  }
  return out;
}

std::vector<Finding> dullParts(const std::vector<Bar>& bars, double songLoudness, const Limits& limits) {
  std::vector<int> heard;  // the bars that count: a pause or the fade at the end is dark by itself
  for (size_t i = 0; i < bars.size(); ++i)
    if (bars[i].level >= songLoudness - limits.dullQuietDb) heard.push_back(static_cast<int>(i));
  const auto bar = [&](int i) -> const Bar& { return bars[static_cast<size_t>(heard[static_cast<size_t>(i)])]; };
  const int n = static_cast<int>(heard.size()), least = std::max(1, limits.dullBars);
  if (n < 2 * least) return {};
  std::vector<double> sum(static_cast<size_t>(n) + 1, 0.0);
  for (int i = 0; i < n; ++i) sum[static_cast<size_t>(i) + 1] = sum[static_cast<size_t>(i)] + std::max(-100.0, bar(i).highs);
  // The part that stands out most from the rest (the two means and how many bars each stands on). A very long song
  // is walked in steps.
  double best = 0, weaker = 0;
  int from = -1, to = -1;
  const int step = std::max(1, n / 1500);
  for (int i = least; i + least <= n; i += step)
    for (int j = i + least; j <= n; j += step) {
      const double in = j - i, out = n - in;
      const double part = (sum[static_cast<size_t>(j)] - sum[static_cast<size_t>(i)]) / in;
      const double rest = (sum[static_cast<size_t>(n)] - sum[static_cast<size_t>(j)] + sum[static_cast<size_t>(i)]) / out;
      const double q = (rest - part) * std::sqrt(in * out / n);
      if (q > best) best = q, weaker = rest - part, from = i, to = j;
    }
  if (from < 0 || weaker < limits.dullDb) return {};
  double inside = 0, outside = 0;  // means of the bars' levels, so that a loud bar does not stand for a quiet part
  for (int i = 0; i < n; ++i) (i >= from && i < to ? inside : outside) += bar(i).level;
  if (outside / (n - (to - from)) - inside / (to - from) > limits.dullLoudDb) return {};
  Finding f;
  f.kind = Kind::Dull;
  f.wholeSong = false;
  f.firstBar = heard[static_cast<size_t>(from)], f.lastBar = heard[static_cast<size_t>(to - 1)];
  f.amount = weaker;
  return {f};
}

std::vector<Finding> peaks(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start, const Limits& limits) {
  float most = 0;
  size_t at = 0;
  for (size_t c = 0; c < audio.channels; ++c)
    for (size_t i = 0; i < audio.frames; ++i)
      if (const float v = std::fabs(audio.at(c, i)); v > most) most = v, at = i;
  const double over = 20 * std::log10(std::max(1e-9, static_cast<double>(most)));
  if (sampleRate <= 0 || over < limits.peakDb) return {};
  Finding f;
  f.kind = Kind::Peaks;
  f.wholeSong = false;
  f.firstBar = f.lastBar = f.worstBar = barAt(song, start, static_cast<double>(at) / sampleRate);
  f.amount = over;
  if (!song.mixer.empty()) f.causes.push_back({song.mixer[0].id, -1});
  return {f};
}

std::vector<Finding> oneSided(const AudioBuffer& audio, int sampleRate, const Limits& limits) {
  if (audio.channels < 2 || audio.frames == 0 || sampleRate <= 0) return {};
  double side[2];
  for (size_t c = 0; c < 2; ++c) {
    AudioBuffer one(1, audio.frames);
    for (size_t i = 0; i < audio.frames; ++i) one.at(0, i) = audio.at(c, i);
    double sum = 0;
    for (double e : weightedBlocks(one, sampleRate, std::max<size_t>(1, static_cast<size_t>(sampleRate) / 100))) sum += e;
    side[c] = sum;
  }
  const double left = std::clamp(db(side[0]) - db(side[1]), -60.0, 60.0);
  if (std::fabs(left) < limits.sideDb) return {};
  Finding f;
  f.kind = Kind::Side;
  f.amount = left;
  return {f};
}

std::vector<Finding> rumble(const AudioBuffer& audio, int sampleRate, const Limits& limits) {
  if (audio.frames == 0 || sampleRate <= 0) return {};
  double low = 0, all = 0;
  for (size_t c = 0; c < std::min<size_t>(2, audio.channels); ++c) {
    Pass h1(true, 2, 0.7071, sampleRate), l1(false, kRumbleHz, kQ1, sampleRate), l2(false, kRumbleHz, kQ2, sampleRate);
    for (size_t i = 0; i < audio.frames; ++i) {
      const double x = audio.at(c, i), y = l2.run(l1.run(h1.run(x)));
      low += y * y, all += x * x;
    }
  }
  const double under = db(low) - db(all);
  if (all <= 0 || under < limits.rumbleDb) return {};
  Finding f;
  f.kind = Kind::Rumble;
  f.amount = -under;
  return {f};
}

std::vector<Finding> endSilence(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start, const Limits& limits) {
  const float floor = static_cast<float>(std::pow(10.0, limits.endDb / 20));
  size_t last = audio.frames;
  const auto quiet = [&](size_t i) {
    for (size_t c = 0; c < audio.channels; ++c)
      if (std::fabs(audio.at(c, i)) > floor) return false;
    return true;
  };
  while (last > 0 && quiet(last - 1)) --last;
  if (last == 0 || sampleRate <= 0 || static_cast<double>(audio.frames - last) < limits.endSeconds * sampleRate) return {};
  const int bar = barAt(song, start, static_cast<double>(last) / sampleRate, true);
  Finding f;
  f.kind = Kind::EndSilence;
  f.wholeSong = false;
  f.firstBar = f.lastBar = bar;
  f.amount = static_cast<double>(audio.frames - last) / sampleRate;
  return {f};
}

std::vector<Finding> startSilence(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start, const Limits& limits) {
  const float floor = static_cast<float>(std::pow(10.0, limits.endDb / 20));
  size_t first = 0;
  const auto quiet = [&](size_t i) {
    for (size_t c = 0; c < audio.channels; ++c)
      if (std::fabs(audio.at(c, i)) > floor) return false;
    return true;
  };
  while (first < audio.frames && quiet(first)) ++first;
  if (first == audio.frames || sampleRate <= 0 || static_cast<double>(first) < limits.endSeconds * sampleRate) return {};
  Finding f;
  f.kind = Kind::StartSilence;
  f.wholeSong = false;
  f.firstBar = f.lastBar = barAt(song, start, static_cast<double>(first) / sampleRate);
  f.amount = static_cast<double>(first) / sampleRate;
  return {f};
}

std::vector<Finding> between(const Song& song, const AudioBuffer& audio, int sampleRate, Tick start, const Limits& limits) {
  // The curve can only pass full scale near samples that come close to it: the loudest places are looked at.
  constexpr size_t kPart = 512, kEdge = 64, kFade = 36, kPlaces = 2000;
  struct Place {
    float top;
    size_t channel, at, peak;
  };
  std::vector<Place> places;
  double most = -300, sample = 0;
  size_t at = 0;
  for (size_t c = 0; c < audio.channels; ++c)
    for (size_t a = 0; a < audio.frames; a += kPart) {
      float top = 0;
      size_t peak = a;
      for (size_t i = a; i < std::min(audio.frames, a + kPart); ++i)
        if (const float v = std::fabs(audio.at(c, i)); v > top) top = v, peak = i;
      sample = std::max(sample, static_cast<double>(top));
      if (top >= 0.7f) places.push_back({top, c, a, peak});
    }
  if (places.size() > kPlaces) {
    std::nth_element(places.begin(), places.begin() + kPlaces, places.end(), [](const Place& a, const Place& b) { return a.top > b.top; });
    places.resize(kPlaces);
  }
  for (const Place& p : places) {
    const size_t from = p.at > kEdge ? p.at - kEdge : 0, to = std::min(audio.frames, p.at + kPart + kEdge);
    std::vector<float> x(to - from);
    for (size_t i = from; i < to; ++i) x[i - from] = audio.at(p.channel, i);
    // (cut off sharply, a loud low note would ring at the cut)
    for (size_t i = 0; i < kFade; ++i) {
      const float k = static_cast<float>(0.5 - 0.5 * std::cos(3.14159265358979323846 * (static_cast<double>(i) + 0.5) / kFade));
      if (from > 0) x[i] *= k;
      if (to < audio.frames) x[x.size() - 1 - i] *= k;
    }
    if (const double d = presetcheck::truePeakDb(x); d > most) most = d, at = p.peak;
  }
  if (sampleRate <= 0 || most <= limits.betweenDb || 20 * std::log10(std::max(1e-9, sample)) >= limits.peakDb) return {};
  Finding f;
  f.kind = Kind::Between;
  f.wholeSong = false;
  f.firstBar = f.lastBar = f.worstBar = barAt(song, start, static_cast<double>(at) / sampleRate);
  f.amount = most;
  return {f};
}

std::vector<Finding> squashed(const AudioBuffer& audio, double songLoudness, const Limits& limits) {
  float most = 0;
  for (size_t c = 0; c < audio.channels; ++c)
    for (size_t i = 0; i < audio.frames; ++i) most = std::max(most, std::fabs(audio.at(c, i)));
  const double over = 20 * std::log10(std::max(1e-9, static_cast<double>(most))) - songLoudness;
  if (over >= limits.squashedDb || songLoudness < limits.squashedLoud) return {};
  Finding f;
  f.kind = Kind::Squashed;
  f.amount = over;
  return {f};
}

std::vector<Finding> wideBass(const AudioBuffer& audio, int sampleRate, const Limits& limits) {
  if (audio.channels < 2 || audio.frames == 0 || sampleRate <= 0) return {};
  double both = 0, one = 0, all = 0;
  Pass hp[2] = {{true, 25, kQ1, static_cast<double>(sampleRate)}, {true, 25, kQ1, static_cast<double>(sampleRate)}};
  Pass l1[2] = {{false, kLowHz, kQ1, static_cast<double>(sampleRate)}, {false, kLowHz, kQ1, static_cast<double>(sampleRate)}};
  Pass l2[2] = {{false, kLowHz, kQ2, static_cast<double>(sampleRate)}, {false, kLowHz, kQ2, static_cast<double>(sampleRate)}};
  for (size_t i = 0; i < audio.frames; ++i) {
    double y[2];
    for (size_t c = 0; c < 2; ++c) {
      const double x = audio.at(c, i);
      all += x * x;
      y[c] = l2[c].run(l1[c].run(hp[c].run(x)));
    }
    both += y[0] * y[0] + y[1] * y[1], one += 0.5 * (y[0] + y[1]) * (y[0] + y[1]);
  }
  const double lost = std::min(kMaxMonoLoss, db(both) - db(one));
  if (all <= 0 || lost < limits.wideBassDb || db(both) - db(all) < limits.wideBassUnderDb) return {};
  Finding f;
  f.kind = Kind::WideBass;
  f.amount = lost;
  return {f};
}

std::vector<Finding> buried(const std::vector<Share>& all, double seconds, const Limits& limits) {
  std::vector<Finding> out;
  const std::vector<Spectrum> sum = together(all);
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].reverb || all[i].partly) continue;
    const Heard h = heard(all, sum, i, seconds, limits.coverDb);
    if (h.plays < limits.buriedSeconds || h.covered < limits.coveredPart) continue;
    Finding f;
    f.kind = Kind::Buried;
    f.track = all[i].track;
    f.amount = h.covered;
    f.tracks = h.by;
    out.push_back(f);
  }
  return out;
}

std::vector<Finding> trackMono(const std::vector<Share>& all, const Limits& limits) {
  const auto level = [](const Share& a, bool mono) {
    double e = 0;
    for (const Step& s : a.steps) e += mono ? static_cast<double>(s.mono) : static_cast<double>(s.left) + s.right;
    return e;
  };
  double whole = 0;
  for (const Share& a : all) whole += level(a, false);
  std::vector<Finding> out;
  for (const Share& a : all) {
    const double both = level(a, false), lost = std::min(kMaxMonoLoss, db(both) - db(level(a, true)));
    if (a.reverb || a.partly || both <= 0 || lost < limits.trackMonoDb || db(both) - db(whole) < limits.trackMonoUnderDb) continue;
    Finding f;
    f.kind = Kind::TrackMono;
    f.track = a.track;
    f.amount = lost;
    out.push_back(f);
  }
  return out;
}

void nameTracks(Finding& f, const Song& song, const std::vector<Bar>& bars, const std::vector<Share>& all, double seconds, Tick start) {
  if (all.empty() || seconds <= 0) return;
  TempoMap tempo;
  tempo.build(song);
  const double t0 = tempo.secondsAt(static_cast<double>(start));
  const int n = static_cast<int>(bars.size());
  // The steps of bars first..last (clipped to the song), and what a step counts, added up over them.
  const auto over = [&](const Share& a, int first, int last, const std::function<double(const Step&)>& of) {
    first = std::max(0, first), last = std::min(n - 1, last);
    if (first > last) return 0.0;
    const auto step = [&](Tick t) { return static_cast<size_t>(std::max(0.0, (tempo.secondsAt(static_cast<double>(t)) - t0) / seconds)); };
    const size_t from = step(bars[static_cast<size_t>(first)].start), to = std::min(a.steps.size(), step(bars[static_cast<size_t>(last)].end));
    double v = 0;
    for (size_t s = from; s < to; ++s) v += of(a.steps[s]);
    return to > from ? v / static_cast<double>(to - from) : 0.0;
  };
  const int first = f.wholeSong ? 0 : f.firstBar, last = f.wholeSong ? n - 1 : f.lastBar;
  const auto level = [](const Step& s) { return static_cast<double>(s.left) + s.right; };
  switch (f.kind) {
    case Kind::MonoLoss: f.tracks = leading(all, [&](const Share& a) { return over(a, first, last, [&](const Step& s) { return level(s) - s.mono; }); }); break;
    case Kind::WideBass:
      f.tracks = leading(all, [&](const Share& a) { return over(a, first, last, [&](const Step& s) { return static_cast<double>(s.bands[0]) + s.bands[1] + s.bands[2] - s.lowMono; }); });
      break;
    case Kind::Side: f.tracks = leading(all, [&](const Share& a) { return over(a, first, last, [&](const Step& s) { return f.amount > 0 ? s.left - s.right : s.right - s.left; }); }); break;
    case Kind::Rumble: f.tracks = leading(all, [&](const Share& a) { return over(a, first, last, [](const Step& s) { return static_cast<double>(s.bands[0]); }); }); break;
    case Kind::Peaks:
    case Kind::Between: f.tracks = leading(all, [&](const Share& a) { return over(a, first, last, level); }); break;
    case Kind::Drop: f.tracks = leading(all, [&](const Share& a) { return over(a, first - 2, first - 1, level) - over(a, first, last, level); }); break;
    case Kind::Dull: {
      const auto highs = [](const Step& s) {
        double e = 0;
        for (size_t b = static_cast<size_t>(bandOf(kHighsHz)) + 1; b < kBands; ++b) e += s.bands[b];
        return e;
      };
      f.tracks = leading(all, [&](const Share& a) {
        const double before = over(a, 0, first - 1, highs), after = over(a, last + 1, n - 1, highs), rest = first + n - 1 - last;
        return rest > 0 ? (before * first + after * (n - 1 - last)) / rest - over(a, first, last, highs) : 0.0;
      });
      break;
    }
    default: break;
  }
}

std::vector<Finding> monoLosses(const Song& song, const std::vector<Bar>& bars, double songLoudness, const Limits& limits) {
  std::vector<Finding> out;
  if (bars.empty()) return out;
  const int n = static_cast<int>(bars.size());
  const auto judged = [&](int i) { return bars[static_cast<size_t>(i)].level >= songLoudness - limits.quietDb; };
  const auto fill = [&](Finding& f, int first, int last) {
    f.kind = Kind::MonoLoss;
    f.firstBar = first, f.lastBar = last;
    f.amount = lossOver(bars, first, last);
    for (int i = first; i <= last; ++i)
      if (judged(i) && bars[static_cast<size_t>(i)].monoLoss > f.worst) f.worst = bars[static_cast<size_t>(i)].monoLoss, f.worstBar = i;
    f.causes = wideners(song);
  };
  if (lossOver(bars, 0, n - 1) >= limits.monoSongDb) {
    Finding f;
    fill(f, 0, n - 1);
    out.push_back(f);
    return out;
  }
  for (int i = 0; i < n; ++i) {
    int j = i;
    while (j < n && judged(j) && bars[static_cast<size_t>(j)].monoLoss >= limits.monoBarDb) ++j;
    if (j - i >= limits.monoBars) {
      Finding f;
      f.wholeSong = false;
      fill(f, i, j - 1);
      out.push_back(f);
    }
    i = std::max(i, j);
  }
  return out;
}

Profile profileOf(const AudioBuffer& audio, int sampleRate) {
  Profile p;
  if (audio.channels < 1 || audio.frames == 0 || sampleRate <= 0) return p;
  p.seconds = static_cast<double>(audio.frames) / sampleRate;
  p.loudness = integratedLoudness(audio, sampleRate);
  if (p.loudness <= -70) return p;
  for (int t = 0; t < kTones; ++t) {
    double sum = 0;
    for (size_t c = 0; c < 2; ++c) {
      Pass h1(true, kToneHz[t], kQ1, sampleRate), h2(true, kToneHz[t], kQ2, sampleRate), l1(false, kToneHz[t + 1], kQ1, sampleRate), l2(false, kToneHz[t + 1], kQ2, sampleRate);
      const size_t from = std::min(c, audio.channels - 1);  // a mono file plays from both sides
      for (size_t i = 0; i < audio.frames; ++i) {
        const double y = l2.run(l1.run(h2.run(h1.run(audio.at(from, i)))));
        sum += y * y;
      }
    }
    p.tones[static_cast<size_t>(t)] = std::max(-100.0, db(sum / static_cast<double>(audio.frames)) - p.loudness);
  }
  // Short-term loudness (3 s) every 100 ms, gated at -70 LUFS and 20 LU under the mean of what is left.
  const std::vector<double> blocks = weightedBlocks(audio, sampleRate, std::max<size_t>(1, static_cast<size_t>(sampleRate) / 10));
  std::vector<double> loud;
  double run = 0, mean = 0;
  for (size_t i = 0; i < blocks.size(); ++i) {
    run += blocks[i];
    if (i >= 30) run -= blocks[i - 30];
    if (i >= 29 && -0.691 + db(run / 30) > -70) loud.push_back(run / 30), mean += run / 30;
  }
  if (loud.empty()) return p;
  const double gate = mean / static_cast<double>(loud.size()) * energyOf(-20);
  loud.erase(std::remove_if(loud.begin(), loud.end(), [&](double e) { return e < gate; }), loud.end());
  std::sort(loud.begin(), loud.end());
  const auto at = [&](double part) { return db(loud[static_cast<size_t>(std::lround(part * static_cast<double>(loud.size() - 1)))]); };
  p.range = at(0.95) - at(0.10);
  for (double v : {p.seconds, p.loudness, p.tones[0], p.tones[1], p.tones[2], p.tones[3]}) p.id = (p.id ^ static_cast<uint32_t>(std::lround(v * 10))) * 16777619u;
  return p;
}

std::vector<Finding> against(const Report& song, const Profile& ref, const Limits& limits) {
  std::vector<Finding> out;
  const Profile& own = song.profile;
  if (own.loudness <= -70 || ref.loudness <= -70) return out;
  const auto add = [&](Kind kind, double amount, int tone = -1) {
    Finding f;
    f.kind = kind;
    f.amount = amount;
    f.tone = tone;
    f.reference = ref.id;
    if (tone >= 0 && amount > 0) f.tracks = song.toneTracks[static_cast<size_t>(tone)];
    out.push_back(f);
  };
  for (int t = 0; t < kTones; ++t) {
    const double d = own.tones[static_cast<size_t>(t)] - ref.tones[static_cast<size_t>(t)];
    if (std::fabs(d) >= limits.refToneDb) add(Kind::RefTone, d, t);
  }
  if (std::fabs(own.loudness - ref.loudness) >= limits.refLoudDb) add(Kind::RefLoudness, own.loudness - ref.loudness);
  if (std::min(own.seconds, ref.seconds) >= limits.refSeconds && std::fabs(own.range - ref.range) >= limits.refRangeDb) add(Kind::RefRange, own.range - ref.range);
  return out;
}

namespace {

// Leaves the causes that the sound of the finding's tracks goes through: their own, their groups' and the Master's.
void onTheWay(Finding& f, const Song& song) {
  if (f.tracks.empty() || song.mixer.empty()) return;
  std::set<ObjectId> on(f.tracks.begin(), f.tracks.end());
  on.insert(song.mixer[0].id);
  for (bool more = true; more;) {
    more = false;
    for (const MixerTrack& m : song.mixer)
      if (on.count(m.id))
        for (const Send& s : m.sends)
          if (!s.sidechain && s.level > 0) more = on.insert(s.to).second || more;
  }
  f.causes.erase(std::remove_if(f.causes.begin(), f.causes.end(), [&](const Place& c) { return !on.count(c.track); }), f.causes.end());
}

}  // namespace

Report check(const Song& song, const RenderResult& mix, const Limits& limits, const TrackLevels& levels, const Song* routes) {
  Report r;
  r.cancelled = mix.cancelled;
  r.error = mix.error;
  if (r.cancelled || !r.error.empty()) return r;
  r.bars = measureBars(song, mix.audio, mix.sampleRate, mix.start);
  r.loudness = integratedLoudness(mix.audio, mix.sampleRate);
  const auto add = [&](const std::vector<Finding>& v) { r.findings.insert(r.findings.end(), v.begin(), v.end()); };
  const bool heard = !r.bars.empty() && r.loudness > -70;
  const std::vector<Share> parts = heard ? shares(routes ? *routes : song, levels, &song) : std::vector<Share>{};
  if (heard) add(peaks(song, mix.audio, mix.sampleRate, mix.start, limits)), add(between(song, mix.audio, mix.sampleRate, mix.start, limits));
  // A track that never plays is not missed.
  const auto played = [&](std::vector<Finding> v) {
    const auto silent = [&](const Finding& f) {
      const auto at = std::find(levels.ids.begin(), levels.ids.end(), f.track);
      if (at == levels.ids.end()) return !levels.ids.empty();
      const size_t k = static_cast<size_t>(at - levels.ids.begin());
      const auto sounds = [&](const std::vector<std::vector<Step>>& v) { return k < v.size() && std::any_of(v[k].begin(), v[k].end(), [](const Step& s) { return s.left + s.right > 0; }); };
      return !sounds(levels.tracks) && !sounds(levels.pre);
    };
    v.erase(std::remove_if(v.begin(), v.end(), silent), v.end());
    return v;
  };
  add(played(noPath(song)));
  add(played(reverbOnlyTracks(song)));
  if (heard) add(buried(parts, levels.seconds, limits)), add(trackMono(parts, limits));
  if (heard) {
    add(doubled(song));
    r.monoLoss = lossOver(r.bars, 0, static_cast<int>(r.bars.size()) - 1);
    add(monoLosses(song, r.bars, r.loudness, limits));
    add(wideBass(mix.audio, mix.sampleRate, limits));
    add(oneSided(mix.audio, mix.sampleRate, limits));
    add(dullParts(r.bars, r.loudness, limits));
    add(drops(r.bars, r.loudness, limits));
    add(squashed(mix.audio, r.loudness, limits));
  }
  if (heard) add(lowBoosts(song, limits)), add(rumble(mix.audio, mix.sampleRate, limits)), add(twoReverbs(song));
  if (heard) add(startSilence(song, mix.audio, mix.sampleRate, mix.start, limits)), add(endSilence(song, mix.audio, mix.sampleRate, mix.start, limits));
  if (heard) {
    r.profile = profileOf(mix.audio, mix.sampleRate);
    for (int t = 0; t < kTones; ++t)
      r.toneTracks[static_cast<size_t>(t)] = leading(parts, [&](const Share& a) {
        double e = 0;
        for (const Step& s : a.steps)
          for (int b = bandOf(kToneHz[t]); b <= bandOf(kToneHz[t + 1]) && b < static_cast<int>(kBands); ++b) e += s.bands[static_cast<size_t>(b)];
        return e;
      });
  }
  for (Finding& f : r.findings)
    if (f.kind != Kind::Buried) {
      nameTracks(f, song, r.bars, parts, levels.seconds, mix.start);
      if (f.kind == Kind::MonoLoss) onTheWay(f, song);
    }
  return r;
}

Report run(const Song& song, RenderJob job, const Limits& limits) {
  job.scope = RenderScope::Song;
  job.loops = 1;
  job.tail = TailMode::Cut;
  job.channels = 2;
  job.insertEffects = job.masterEffects = true;
  // Frozen tracks and channels play their renders, as in an export: measured at the rate those were made at.
  Song played;
  const auto rateOf = [](const auto& units) {
    for (const auto& u : units)
      if (u.freeze.frozen() && u.freeze.sampleRate > 0) return u.freeze.sampleRate;
    return 0;
  };
  const int rate = rateOf(song.mixer) ? rateOf(song.mixer) : rateOf(song.channels);
  if (rate) {
    job.sampleRate = rate;
    played = song;
    for (auto& c : played.channels)
      if (c.freeze.frozen() && c.freeze.sampleRate != rate) c.freeze = {};
    for (auto& m : played.mixer)
      if (m.freeze.frozen() && m.freeze.sampleRate != rate) m.freeze = {};
    played = freeze::exportView(played, job.frozen);
  }
  const auto frozen = job.frozen.mixers;
  TrackMeter meter(job.sampleRate);
  job.trackOut = [&](const TrackOut& out) { meter.hear(out); };
  const RenderResult mix = renderAudio(rate ? played : song, job);
  TrackLevels levels = meter.take();
  for (const auto& [id, render] : frozen) levels.frozen.insert(id);
  return check(song, mix, limits, levels, rate ? &played : nullptr);
}

}  // namespace gl::mixcheck
