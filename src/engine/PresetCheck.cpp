// Gridline - K-481 preset check (see PresetCheck.h).
#include "PresetCheck.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include "../core/AudioBuffer.h"
#include "../core/Song.h"
#include "../core/WavWriter.h"
#include "../packs/Packs.h"
#include "Effects.h"
#include "Generators.h"
#include "Program.h"

namespace gl::presetcheck {

namespace {

constexpr double kPi = 3.141592653589793;

struct Biquad {
  double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  double run(double x) {
    const double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};

// BS.1770's K-weighting at any sample rate: a high shelf (+4 dB above about 1.7 kHz) then a high pass (about 38 Hz).
void kWeighting(double fs, Biquad& shelf, Biquad& hp) {
  {
    const double f0 = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
    const double k = std::tan(kPi * f0 / fs), vh = std::pow(10.0, g / 20.0), vb = std::pow(vh, 0.4996667741545416);
    const double a0 = 1.0 + k / q + k * k;
    shelf.b0 = (vh + vb * k / q + k * k) / a0, shelf.b1 = 2.0 * (k * k - vh) / a0, shelf.b2 = (vh - vb * k / q + k * k) / a0;
    shelf.a1 = 2.0 * (k * k - 1.0) / a0, shelf.a2 = (1.0 - k / q + k * k) / a0;
  }
  {
    const double f0 = 38.13547087602444, q = 0.5003270373238773;
    const double k = std::tan(kPi * f0 / fs), a0 = 1.0 + k / q + k * k;
    hp.b0 = 1.0, hp.b1 = -2.0, hp.b2 = 1.0, hp.a1 = 2.0 * (k * k - 1.0) / a0, hp.a2 = (1.0 - k / q + k * k) / a0;
  }
}

double dbOf(double amp) { return amp > 1e-15 ? 20.0 * std::log10(amp) : -300.0; }

}  // namespace

double integratedLufs(const std::vector<float>& L, const std::vector<float>& R, double sampleRate) {
  const size_t n = std::min(L.size(), R.empty() ? L.size() : R.size());
  const size_t block = static_cast<size_t>(0.4 * sampleRate), hop = static_cast<size_t>(0.1 * sampleRate);
  if (n < block || block == 0) return -300;
  std::vector<double> wl(n), wr(n);
  Biquad s1, h1, s2, h2;
  kWeighting(sampleRate, s1, h1), kWeighting(sampleRate, s2, h2);
  for (size_t i = 0; i < n; ++i) {
    wl[i] = h1.run(s1.run(L[i]));
    wr[i] = h2.run(s2.run(R.empty() ? L[i] : R[i]));
  }
  std::vector<double> z;  // mean square (both channels summed) per block
  for (size_t at = 0; at + block <= n; at += hop) {
    double a = 0, b = 0;
    for (size_t i = at; i < at + block; ++i) a += wl[i] * wl[i], b += wr[i] * wr[i];
    z.push_back((a + b) / static_cast<double>(block));
  }
  auto loud = [](double ms) { return ms > 0 ? -0.691 + 10.0 * std::log10(ms) : -300.0; };
  auto gatedMean = [&](double floorLufs) {
    double s = 0;
    int c = 0;
    for (double v : z)
      if (loud(v) > floorLufs) s += v, ++c;
    return c ? s / c : 0.0;
  };
  const double abs = gatedMean(-70.0);
  if (abs <= 0) return -300;
  const double rel = gatedMean(loud(abs) - 10.0);
  return rel > 0 ? loud(rel) : -300;
}

double truePeakDb(const std::vector<float>& x) {
  // 4x oversampling by a Kaiser-windowed sinc (48 taps a phase, beta 8, each phase normalised to unity gain at
  // DC): the peaks between samples, as a true-peak meter. A full-scale sine reads its true peak within 0.02 dB.
  constexpr int kOs = 4, kTaps = 48;
  static const auto coef = [] {
    auto i0 = [](double v) {  // modified Bessel function of the first kind, order 0
      double sum = 1, term = 1;
      for (int k = 1; k < 40; ++k) {
        term *= (v / (2.0 * k)) * (v / (2.0 * k));
        sum += term;
      }
      return sum;
    };
    constexpr double kBeta = 8.0, kHalf = kTaps / 2.0;
    std::vector<double> c(static_cast<size_t>(kOs * kTaps));
    for (int p = 0; p < kOs; ++p) {
      double sum = 0;
      for (int t = 0; t < kTaps; ++t) {
        const double u = (t - kTaps / 2 + 1) - static_cast<double>(p) / kOs;  // distance from the output point
        const double sinc = std::fabs(u) < 1e-12 ? 1.0 : std::sin(kPi * u) / (kPi * u);
        const double r = u / kHalf;
        const double w = std::fabs(r) < 1.0 ? i0(kBeta * std::sqrt(1.0 - r * r)) / i0(kBeta) : 0.0;
        c[static_cast<size_t>(p * kTaps + t)] = sinc * w;
        sum += sinc * w;
      }
      for (int t = 0; t < kTaps; ++t) c[static_cast<size_t>(p * kTaps + t)] /= sum;
    }
    return c;
  }();
  double peak = 0;
  const int n = static_cast<int>(x.size());
  for (int i = 0; i < n; ++i) {
    peak = std::max(peak, static_cast<double>(std::fabs(x[static_cast<size_t>(i)])));
    for (int p = 1; p < kOs; ++p) {
      double s = 0;
      for (int t = 0; t < kTaps; ++t) {
        const int j = i + t - kTaps / 2 + 1;
        if (j >= 0 && j < n) s += coef[static_cast<size_t>(p * kTaps + t)] * x[static_cast<size_t>(j)];
      }
      peak = std::max(peak, std::fabs(s));
    }
  }
  return dbOf(peak);
}

namespace {

constexpr double kSr = 48000;
constexpr int kBlock = 256;
constexpr double kLen = 3.5;  // s: the phrase and its tail

// The instruments' phrase (K-481 plan, until the category phrases): a low and a middle note, a three-note
// chord, a high note, at 120 BPM, velocities 0.7-0.9, then a release tail.
struct Note {
  double at, len, pitch;
  float vel;
};
const Note kPhrase[] = {{0.0, 0.45, 48, 0.8f}, {0.5, 0.45, 60, 0.8f}, {1.0, 0.9, 48, 0.7f}, {1.0, 0.9, 52, 0.7f},
                        {1.0, 0.9, 55, 0.7f},  {2.0, 0.4, 67, 0.9f}};

// K-481: the phrase a categorised preset is measured on (the plan's reference phrases), 120 BPM, within 3 s
// so the last 0.5 s is tail. An uncategorised preset plays the generic kPhrase above.
std::vector<Note> phraseFor(const std::string& category) {
  std::vector<Note> v;
  const double e = 0.25, s16 = 0.125;  // an eighth and a sixteenth at 120 BPM
  if (category == "Bass") {  // a two-bar line in C1-C2, eighths
    const double p[] = {36, 36, 43, 36, 39, 36, 46, 48, 36, 36, 43, 36, 41, 39, 36, 34};
    for (int i = 0; i < 12; ++i) v.push_back({i * e, e * 0.85, p[i], i % 2 ? 0.7f : 0.9f});
  } else if (category == "Lead") {  // a melody in C4-C5, eighths and longer notes
    const double p[] = {72, 74, 75, 79, 77, 75, 74, 72, 70, 72};
    const double l[] = {1, 1, 1, 2, 1, 1, 1, 2, 1, 1};
    double t = 0;
    for (int i = 0; i < 10 && t < 2.5; ++i) v.push_back({t, l[i] * e * 0.95, p[i], 0.85f}), t += l[i] * e;
  } else if (category == "Pad" || category == "Brass & Strings" || category == "Texture") {  // held chords
    const double c1[] = {48, 55, 60, 63}, c2[] = {46, 53, 58, 62};
    for (double n : c1) v.push_back({0.0, 1.45, n, 0.75f});
    for (double n : c2) v.push_back({1.5, 1.0, n, 0.75f});
  } else if (category == "Keys") {  // chords on the beat and a melody over them
    const double c[] = {48, 55, 63};
    for (int b = 0; b < 5; ++b)
      for (double n : c) v.push_back({b * 0.5, 0.45, n + (b >= 3 ? -2 : 0), 0.7f});
    const double m[] = {72, 75, 74, 70, 72};
    for (int i = 0; i < 5; ++i) v.push_back({i * 0.5 + 0.25, 0.22, m[i], 0.8f});
  } else if (category == "Pluck" || category == "Bell" || category == "Sequence") {  // a sixteenth arpeggio, C3-C5
    const double a[] = {48, 55, 60, 63, 67, 72, 67, 63};
    for (int i = 0; i < 20; ++i) v.push_back({i * s16, s16 * 0.8, a[i % 8], i % 4 ? 0.7f : 0.9f});
  }
  if (v.empty()) v.assign(std::begin(kPhrase), std::end(kPhrase));  // Init, FX and anything else: the generic phrase
  return v;
}

// K-481 drums (user rule (a), 2026-12-12): a drum instrument (plugin category "Drums") plays a two-bar eighth-note
// pattern at 120 BPM on its own pieces, whatever the preset's category. A one-piece drum plays every eighth on
// C5 (60), accents on the beat. A kit plays its first three pieces that sound (the order of its pads): the first on
// beats 1 and 3 (and the "and" of 3 in bar 2), the second on 2 and 4, the third on every eighth. The pieces' keys
// come from the preset: "<pad> key" / "<pad> note" parameters (a note of -1 follows "Base note" + the pad's
// index), skipping a muted pad; else "Base note" + 0, 1, 2.
std::vector<double> drumKeys(const PluginInfo& info, const PluginState& st) {
  auto value = [&](size_t k) { return k < st.params.size() ? static_cast<double>(st.params[k]) : info.params[k].def; };
  double base = -1;
  for (size_t k = 0; k < info.params.size(); ++k)
    if (info.params[k].name == "Base note") base = value(k);
  std::vector<double> keys;
  int pad = 0;
  for (size_t k = 0; k < info.params.size() && keys.size() < 3; ++k) {
    const ParamDesc& d = info.params[k];
    if (d.unit != "note" && d.unit != "note-auto") continue;
    const std::string& n = d.name;
    const size_t sp = n.rfind(' ');
    if (n == "Base note" || sp == std::string::npos || (n.compare(sp, std::string::npos, " key") != 0 && n.compare(sp, std::string::npos, " note") != 0))
      continue;
    const std::string mute = n.substr(0, sp) + " mute";
    bool muted = false;
    for (size_t m = 0; m < info.params.size(); ++m)
      if (info.params[m].name == mute) muted = value(m) >= 0.5;
    double key = value(k);
    if (key < 0) key = (base >= 0 ? base : 60.0) + pad;
    ++pad;
    if (!muted) keys.push_back(std::round(key));
  }
  if (keys.empty() && base >= 0) keys = {base, base + 1, base + 2};
  if (keys.empty()) keys = {60};
  return keys;
}

std::vector<Note> drumPhrase(const std::vector<double>& keys) {
  std::vector<Note> v;
  const double e = 0.25;  // an eighth at 120 BPM
  for (int i = 0; i < 16; ++i) {
    const bool beat = i % 2 == 0;
    if (keys.size() == 1) {
      v.push_back({i * e, e * 0.5, keys[0], beat ? 0.9f : 0.7f});
      continue;
    }
    const int inBar = i % 8;
    if (inBar == 0 || inBar == 4 || (i == 13)) v.push_back({i * e, e * 0.5, keys[0], 0.9f});
    if (inBar == 2 || inBar == 6) v.push_back({i * e, e * 0.5, keys[1], 0.85f});
    if (keys.size() > 2) v.push_back({i * e, e * 0.5, keys[2], beat ? 0.75f : 0.6f});
  }
  return v;
}

bool isDrum(const PluginInfo& info) { return info.kind == PluginKind::Generator && info.category == "Drums"; }

// The effects' source: synthesized drums (kick, snare, hats), a bass and a pad, normalized to -18 LUFS.
struct Source {
  std::vector<float> L, R;
};
const Source& source() {
  static const Source s = [] {
    Source o;
    const size_t n = static_cast<size_t>(kLen * kSr);
    o.L.assign(n, 0.f), o.R.assign(n, 0.f);
    uint32_t seed = 0x13579BDu;
    auto rnd = [&] {
      seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
      return static_cast<double>(static_cast<int32_t>(seed)) / 2147483648.0;
    };
    for (size_t i = 0; i < n; ++i) {
      const double t = static_cast<double>(i) / kSr, beat = std::fmod(t, 0.5), eighth = std::fmod(t, 0.25);
      const int b = static_cast<int>(t / 0.5);
      double l = 0, r = 0;
      if (b % 2 == 0 && beat < 0.25) {  // kick on 1 and 3
        const double k = 0.8 * std::sin(2 * kPi * (48 * beat + 6 * (1 - std::exp(-beat * 35)))) * std::exp(-beat * 14);
        l += k, r += k;
      }
      if (b % 2 == 1 && beat < 0.2) {  // snare on 2 and 4
        const double sn = (0.35 * rnd() + 0.25 * std::sin(2 * kPi * 190 * beat)) * std::exp(-beat * 22);
        l += sn, r += sn;
      }
      if (eighth < 0.05) {  // hats on the eighths
        const double h = 0.12 * rnd() * std::exp(-eighth * 90);
        l += 0.8 * h, r += h;
      }
      const double f = 55.0 * (b % 4 == 3 ? 1.5 : 1.0);  // bass
      const double ph = std::fmod(t * f, 1.0);
      const double bass = 0.22 * (2 * ph - 1) * (0.6 + 0.4 * std::exp(-beat * 6));
      l += bass, r += bass;
      for (double pf : {261.63, 329.63, 392.0}) {  // pad: a C major chord, slow swell
        const double sw = std::min(1.0, t / 0.8) * 0.06;
        l += sw * std::sin(2 * kPi * pf * t), r += sw * std::sin(2 * kPi * pf * 1.003 * t);
      }
      o.L[i] = static_cast<float>(l), o.R[i] = static_cast<float>(r);
    }
    const double g = std::pow(10.0, (-18.0 - integratedLufs(o.L, o.R, kSr)) / 20.0);
    for (size_t i = 0; i < n; ++i) o.L[i] = static_cast<float>(o.L[i] * g), o.R[i] = static_cast<float>(o.R[i] * g);
    return o;
  }();
  return s;
}

// A sample for the sample-based instruments whose preset brings none: a C3 tone with a short noisy attack
// and a click on every quarter (slicers find transients), 2 s, peak -6 dBFS, written once to the temp folder.
const AudioBuffer& referenceBuffer() {
  static const AudioBuffer buf = [] {
    const size_t n = static_cast<size_t>(2.0 * kSr);
    AudioBuffer b(2, n);
    uint32_t seed = 0x2468ACEu;
    for (size_t i = 0; i < n; ++i) {
      const double t = static_cast<double>(i) / kSr, q = std::fmod(t, 0.5);
      seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
      const double nz = static_cast<double>(static_cast<int32_t>(seed)) / 2147483648.0;
      double v = 0;
      for (int h = 1; h <= 6; ++h) v += std::sin(2 * kPi * 130.81 * h * t) / h;
      v = 0.25 * v * std::exp(-t * 0.8) + 0.3 * nz * std::exp(-q * 60);
      b.data[i] = static_cast<float>(0.5 * v), b.data[n + i] = static_cast<float>(0.5 * v);
    }
    return b;
  }();
  return buf;
}

const std::string& referenceSample() {
  static const std::string path = [] {
    const std::string p = (std::filesystem::temp_directory_path() / "gridline-preset-check-reference.wav").string();
    // exempt: dev preset check reference
    writeWav(p, referenceBuffer(), static_cast<int>(kSr), 24);
    return p;
  }();
  return path;
}

// K-481 (coordinator/user, 2026-12-12): plugins whose presets shape the sample (or SoundFont) the user loads. A
// categorised preset of one is judged by its gain against the source: one note at the root key (C4, full velocity)
// held for the reference sample's 2 s, its loudness minus the sample's own, within -6..+3 dB, true peak at most
// -0.5 dBTP. A normalised user sample then plays near its own level.
bool sampleShaping(const PluginInfo& info) {
  // Instruments whose presets shape the user's own audio (K-481; batch 4 added the scratchers, granulars,
  // Kerf and Scribe, coordinator 2026-12-12).
  static const char* const kTypes[] = {"gl.sampler",   "gl.platter",   "gl.seltmann", "gl.patchplayer",
                                       "gl.scratch",   "gl.slicer",    "gl.turntable", "gl.grainscan",
                                       "gl.granular",  "gl.scribe",    "gl.splinescratch"};
  for (const char* t : kTypes)
    if (info.type == t) return true;
  return false;
}

double referenceLufs() {
  static const double lu = [] {
    const AudioBuffer& b = referenceBuffer();
    const size_t n = b.data.size() / 2;
    const std::vector<float> L(b.data.begin(), b.data.begin() + static_cast<std::ptrdiff_t>(n)), R(b.data.begin() + static_cast<std::ptrdiff_t>(n), b.data.end());
    return integratedLufs(L, R, kSr);
  }();
  return lu;
}

struct Render {
  std::vector<float> L, R;
  bool finite = true;
};

Render render(const PluginInfo& info, PluginState st, const std::string& category = {}) {
  Render o;
  const bool through = sampleShaping(info) && !category.empty();  // the sample played through: one note, full velocity
  const std::vector<Note> phrase = isDrum(info) ? drumPhrase(drumKeys(info, st)) : through ? std::vector<Note>{{0.0, 2.0, 60, 1.0f}} : phraseFor(category);
  double end = 0;
  for (const Note& n : phrase) end = std::max(end, n.at + n.len);
  if (isDrum(info)) end = 4.0;  // drums: the two bars (4 s) of the pattern, then 1 s of tail
  const int total = static_cast<int>(std::max(kLen, end + 1.0) * kSr);
  o.L.assign(static_cast<size_t>(total), 0.f), o.R.assign(static_cast<size_t>(total), 0.f);
  ProcessContext c;
  c.sampleRate = kSr, c.tempo = 120, c.ppq = 96, c.playing = true, c.offline = true;
  TempoMap songMap;
  songMap.setConstant(c.tempo, c.ppq);
  c.songMap = &songMap;
  if (info.kind == PluginKind::Generator) {
    if (info.usesSample && st.data.substr(0, st.data.find('\n')).empty()) st.data = referenceSample() + st.data;
    auto g = createGenerator(st.type);
    if (!g) return o;
    ChannelAux aux;
    prepareChannelAux(st, aux);
    g->prepareHost(st, kSr);
    struct Ev {
      int at;
      bool on;
      uint32_t id;
      double pitch;
      float vel;
    };
    std::vector<Ev> evs;
    uint32_t id = 1;
    for (const Note& n : phrase) {
      evs.push_back({static_cast<int>(n.at * kSr), true, id, n.pitch, n.vel});
      evs.push_back({static_cast<int>((n.at + n.len) * kSr), false, id, n.pitch, 0});
      ++id;
    }
    std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.at < b.at; });
    size_t ei = 0;
    for (int pos = 0; pos < total; pos += kBlock) {
      const int n = std::min(kBlock, total - pos);
      c.tick = pos * (c.tempo * c.ppq / 60.0) / kSr;
      c.jumped = pos == 0;
      for (; ei < evs.size() && evs[ei].at < pos + n; ++ei) {
        if (evs[ei].on) g->noteOn(evs[ei].id, evs[ei].pitch, evs[ei].vel, evs[ei].at - pos, NoteProps{});
        else g->noteOff(evs[ei].id, evs[ei].at - pos);
      }
      g->process(st, aux, c, o.L.data() + pos, o.R.data() + pos, n);
    }
  } else {
    const Source& src = source();
    o.L = src.L, o.R = src.R;
    auto fx = createEffect(st.type);
    if (!fx) return o;
    ChannelAux aux;
    packs::prepareAux(st, aux);
    fx->prepareHost(st, kSr);
    std::vector<float> zero(static_cast<size_t>(kBlock) * 2, 0.f), sink(static_cast<size_t>(kBlock) * 2 * (kMaxSendOutputs + 1), 0.f);
    for (int pos = 0; pos < total; pos += kBlock) {
      const int n = std::min(kBlock, total - pos);
      c.tick = pos * (c.tempo * c.ppq / 60.0) / kSr;
      c.jumped = pos == 0;
      std::fill(sink.begin(), sink.end(), 0.f);
      SideIo io;
      io.recvL = zero.data(), io.recvR = zero.data() + kBlock;
      io.sendL = sink.data(), io.sendR = sink.data() + kBlock;
      fx->setSideIo(io);
      fx->processAux(st, aux, c, o.L.data() + pos, o.R.data() + pos, n);
    }
  }
  for (float x : o.L) o.finite = o.finite && std::isfinite(x);
  for (float x : o.R) o.finite = o.finite && std::isfinite(x);
  return o;
}

}  // namespace

const char* expectedSilence(const std::string& type, const std::string& preset) {
  if (type == "gl.mute" && preset == "Muted") return "mutes the signal: silence is its purpose";
  return nullptr;
}

const char* needsContent(const std::string& type) {
  if (type == "gl.patchplayer") return "needs a SoundFont (its presets shape whichever one is loaded)";
  if (type == "gl.samplekeys") return "needs an installed sound set (reference content, not shipped)";
  return nullptr;
}

std::vector<Result> checkPlugin(const PluginInfo& info,
                                const std::function<void(const Result&, const std::vector<float>&, const std::vector<float>&)>& onRender) {
  std::vector<Result> out;
  if (info.kind != PluginKind::Generator && info.kind != PluginKind::Effect) return out;
  const bool instrument = info.kind == PluginKind::Generator;
  for (size_t i = 0; i < info.presets.size(); ++i) {
    const PluginInfo::Preset& pr = info.presets[i];
    Result r;
    r.type = info.type, r.plugin = info.name, r.preset = pr.name, r.category = pr.category;
    r.kind = instrument ? "instrument" : "effect", r.index = static_cast<int>(i);
    const PluginState st = presetState(info, i);
    const auto t0 = std::chrono::steady_clock::now();
    const Render rd = render(info, st, pr.category);
    const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double len = rd.L.empty() ? 0.0 : static_cast<double>(rd.L.size()) / kSr;
    r.renderX = len > 0 ? took / len : 0.0;
    r.finite = rd.finite;
    double peak = 0, sum = 0;
    for (size_t k = 0; k < rd.L.size(); ++k) {
      const double l = rd.L[k], rr = k < rd.R.size() ? rd.R[k] : l;
      if (!std::isfinite(l) || !std::isfinite(rr)) continue;
      peak = std::max({peak, std::fabs(l), std::fabs(rr)});
      sum += 0.5 * (l + rr);
    }
    r.peakDb = dbOf(peak);
    r.dcPct = rd.L.empty() ? 0.0 : 100.0 * std::fabs(sum / static_cast<double>(rd.L.size()));
    if (r.finite) {
      r.truePeakDb = std::max(truePeakDb(rd.L), truePeakDb(rd.R));
      r.lufs = integratedLufs(rd.L, rd.R, kSr);
      if (!instrument) {
        r.inLufs = integratedLufs(source().L, source().R, kSr);
        r.deltaLu = r.lufs > -299 && r.inLufs > -299 ? r.lufs - r.inLufs : 0.0;
      } else if (sampleShaping(info) && !r.category.empty()) {  // the gain against the reference sample
        r.inLufs = referenceLufs();
        r.deltaLu = r.lufs > -299 && r.inLufs > -299 ? r.lufs - r.inLufs : -300.0;
      }
    }
    // The rules (PresetCheck.h).
    char b[96];
    if (!r.finite) r.fails.push_back("not finite");
    if (r.finite && r.peakDb < -60.0 && !expectedSilence(r.type, r.preset)) r.fails.push_back("silent");
    const bool drum = isDrum(info);
    if (r.finite && r.truePeakDb > 0.0 && !drum) std::snprintf(b, sizeof b, "true peak %+.2f dBTP", r.truePeakDb), r.fails.push_back(b);
    // K-481 drums (rule (a)): peak-levelled, true peak -3..-0.5 dBTP on the pattern; loudness reported, not ruled.
    if (r.finite && drum && (r.truePeakDb > -0.5 || r.truePeakDb < -3.0))
      std::snprintf(b, sizeof b, "true peak %+.2f dBTP (drums: -3..-0.5)", r.truePeakDb), r.fails.push_back(b);
    if (r.dcPct >= 0.5) std::snprintf(b, sizeof b, "DC %.2f %%", r.dcPct), r.fails.push_back(b);
    if (!r.category.empty()) {  // K-481: a category from the kind's list
      const auto& allowed = presetCategories(info.kind, info.category);
      if (std::find(allowed.begin(), allowed.end(), r.category) == allowed.end()) r.fails.push_back("category '" + r.category + "' not in the list");
    }
    if (!r.category.empty() && r.finite) {  // every category, Init included (K-481: no exemption)
      const bool shaping = instrument && sampleShaping(info);
      if (shaping && (r.deltaLu < -6.0 || r.deltaLu > 3.0)) std::snprintf(b, sizeof b, "gain %+.1f dB vs the sample (-6..+3)", r.deltaLu), r.fails.push_back(b);
      if (shaping && r.truePeakDb > -0.5) std::snprintf(b, sizeof b, "true peak %+.2f dBTP (sample-shaping: at most -0.5)", r.truePeakDb), r.fails.push_back(b);
      if (instrument && !drum && !shaping && (r.lufs < -16.0 || r.lufs > -10.0)) std::snprintf(b, sizeof b, "level %.1f LUFS (-16..-10)", r.lufs), r.fails.push_back(b);
      // Named exceptions to +2 LU: Creative, and Bus & Master (user decision, 2026-12-13: bus and master
      // processors such as loudness maximisers raise the level by design).
      const double up = r.category == "Creative" || r.category == "Bus & Master" ? 4.0 : 2.0;
      if (!instrument && (r.deltaLu < -2.0 || r.deltaLu > up))
        std::snprintf(b, sizeof b, "level %+.1f LU vs input (-2..+%.0f)", r.deltaLu, up), r.fails.push_back(b);
    }
    if (const char* why = needsContent(r.type); why && r.peakDb < -60.0) r.skipped = why, r.fails.clear();
    if (onRender) onRender(r, rd.L, rd.R);
    out.push_back(std::move(r));
  }
  return out;
}

std::vector<Fit> fitLevel(const PluginInfo& info, int param, double targetLufs, double maxTruePeakDb) {
  std::vector<Fit> out;
  if (param < 0 || static_cast<size_t>(param) >= info.params.size()) return out;
  const ParamDesc& d = info.params[static_cast<size_t>(param)];
  const bool drum = isDrum(info);
  if (drum) targetLufs = 1e9, maxTruePeakDb = -1.0;  // K-481 drums (rule (a)): peak-levelled, -1 dBTP inside -3..-0.5
  const bool shaping = sampleShaping(info);
  if (shaping) targetLufs = referenceLufs(), maxTruePeakDb = -0.5;  // K-481: unity gain against the sample
  for (size_t i = 0; i < info.presets.size(); ++i) {
    PluginState st = presetState(info, i);
    Fit f;
    f.preset = info.presets[i].name;
    f.from = st.params[static_cast<size_t>(param)];
    auto measure = [&](double v, double& lu, double& tp) {
      st.params[static_cast<size_t>(param)] = static_cast<float>(v);
      const Render rd = render(info, st, info.presets[i].category);
      lu = integratedLufs(rd.L, rd.R, kSr), tp = std::max(truePeakDb(rd.L), truePeakDb(rd.R));
    };
    double lo = d.min, hi = d.max, lu = -300, tp = -300;
    for (int k = 0; k < 24; ++k) {  // the largest value that stays under both limits
      const double mid = 0.5 * (lo + hi);
      measure(mid, lu, tp);
      if (lu <= targetLufs && tp <= maxTruePeakDb) lo = mid;
      else hi = mid;
    }
    measure(lo, lu, tp);
    f.to = lo, f.lufs = lu, f.truePeakDb = tp;
    const double gain = lu - referenceLufs();
    f.inWindow = drum ? tp >= -3.0 && tp <= -0.5
                      : shaping ? gain >= -6.0 && gain <= 3.0 && tp <= -0.5 : lu >= -16.0 && lu <= -10.0 && tp <= 0.0;
    out.push_back(f);
  }
  return out;
}

std::string toTsv(const std::vector<Result>& rs) {
  std::string s = "type\tplugin\tindex\tpreset\tcategory\tkind\tfinite\tpeak_db\ttrue_peak_db\tdc_pct\tlufs\tin_lufs\tdelta_lu\trender_x\tfails\tskipped\n";
  char b[512];
  for (const Result& r : rs) {
    std::string f;
    for (const std::string& x : r.fails) f += (f.empty() ? "" : "; ") + x;
    std::snprintf(b, sizeof b, "%s\t%s\t%d\t%s\t%s\t%s\t%d\t%.2f\t%.2f\t%.3f\t%.2f\t%.2f\t%.2f\t%.3f\t%s\t%s\n", r.type.c_str(), r.plugin.c_str(), r.index,
                  r.preset.c_str(), r.category.c_str(), r.kind.c_str(), r.finite ? 1 : 0, r.peakDb, r.truePeakDb, r.dcPct, r.lufs, r.inLufs,
                  r.deltaLu, r.renderX, f.c_str(), r.skipped.c_str());
    s += b;
  }
  return s;
}

}  // namespace gl::presetcheck
