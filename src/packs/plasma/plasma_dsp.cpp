// Gridline — "plasma" pack: the Plasma generator. Notes (poly / mono /
// legato / glide, voice priority, stealing), four envelopes, ten LFOs (drawn,
// path, chaos, sample & hold), the 64-slot modulation matrix, oscillator /
// filter routing with buses, the three effect racks with splitters, the
// arpeggiator and clip player, MPE / MIDI, tuning, oversampling, and the
// prepared data (aux) the runtime reads. Nothing here allocates on the audio
// thread: memory is made in the constructor and in prepareHost (UI thread).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include "../../core/Json.h"
#include "../Packs.h"
#include "plasma_dsp.h"
#include "plasma_graph.h"
#include "plasma_vital.h"
#include "../rest_render.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::plasma {

// ================================================================== parameter maps
namespace {
struct PMap {
  float lo = 0, hi = 1;
  uint8_t kind = 0;  // 0 linear, 1 log, 2 stepped (choice / toggle)
};
const std::vector<PMap>& pmaps() {
  static const std::vector<PMap> v = [] {
    std::vector<PMap> m(kParamCount);
    const PluginInfo* info = findPlugin(kType);
    if (!info) return m;
    for (int k = 0; k < kParamCount && k < static_cast<int>(info->params.size()); ++k) {
      const ParamDesc& d = info->params[static_cast<size_t>(k)];
      PMap& p = m[static_cast<size_t>(k)];
      p.lo = static_cast<float>(d.min);
      p.hi = static_cast<float>(d.kind == ParamKind::Choice ? static_cast<double>(d.choices.size() - 1) : d.max);
      p.kind = d.kind != ParamKind::Continuous ? 2 : d.scale == ParamScale::Log && d.min > 0 ? 1 : 0;
    }
    return m;
  }();
  return v;
}
inline float toNorm(const PMap& p, float v) {
  if (p.hi <= p.lo) return 0;
  if (p.kind == 1) return std::log(std::max(v, p.lo) / p.lo) / std::log(p.hi / p.lo);
  return (v - p.lo) / (p.hi - p.lo);
}
inline float fromNorm(const PMap& p, float n) {
  n = std::clamp(n, 0.f, 1.f);
  if (p.kind == 1) return p.lo * std::pow(p.hi / p.lo, n);
  const float v = p.lo + n * (p.hi - p.lo);
  return p.kind == 2 ? std::round(v) : v;
}

// ================================================================== aux cache
std::mutex& auxMu() {
  static std::mutex m;
  return m;
}
std::map<std::string, std::weak_ptr<const Aux>>& auxCache() {
  static std::map<std::string, std::weak_ptr<const Aux>> c;
  return c;
}
// Imported segment bend (LFO law): the bend control c (-1..1) picks one of 256 shapes; shape value
// q = 1 - k / 255 sets s = 4 q^3 (q <= 0.5) or 1 - 4 (1 - q)^3, r = (s / (1 - s))^2 and
// y(t) = (1 - r^t) / (1 - r). It bends much harder than Plasma's own law and the other way
// round (fitted and verified against the reference's output: a 1 Hz triangle LFO on a level
// with its rising segment at 75 % sits 31.7 dB under the straight one a quarter of the way up).
double bankBend(double t, double c) {
  t = std::clamp(t, 0.0, 1.0);
  const double cs = 0.5 + 0.5 * std::clamp(c, -1.0, 1.0);
  if (std::fabs(cs - 0.5) < 1e-6) return t;
  const double k = std::clamp(std::floor(255.5 - 255.0 * cs + 0.5), 0.0, 255.0);
  const double q = 1.0 - k / 255.0;
  double s = q <= 0.5 ? 4.0 * q * q * q : 1.0 - 4.0 * (1.0 - q) * (1.0 - q) * (1.0 - q);
  s = std::clamp(s, 1e-12, 1.0 - 2e-12);
  const double lr = 2.0 * std::log(s / (1.0 - s));
  if (std::fabs(lr) < 1e-9) return t;
  return std::expm1(t * lr) / std::expm1(lr);
}
double curveAtLaw(const Curve& c, double x, bool bank) {
  if (!bank || c.empty()) return curveAt(c, x);
  if (x <= c.front().x) return c.front().y;
  for (size_t i = 1; i < c.size(); ++i) {
    const CurvePt& a = c[i - 1];
    const CurvePt& b = c[i];
    if (x <= b.x) {
      const double w = b.x - a.x;
      if (w <= 1e-9) return b.y;
      return a.y + (b.y - a.y) * bankBend((x - a.x) / w, b.c);
    }
  }
  return c.back().y;
}
void sampleCurve(const Curve& c, float* out, int n, bool identity) {
  for (int i = 0; i < n; ++i) {
    const double x = static_cast<double>(i) / (n - 1);
    out[i] = c.empty() ? (identity ? static_cast<float>(x) : 0.f) : static_cast<float>(curveAt(c, x));
  }
}
std::array<double, 128> parseTun(const std::string& text, bool& ok) {
  // AnaMark .tun: [Exact Tuning] note N=cents (absolute from 8.1758 Hz) or [Tuning] note N=cents
  std::array<double, 128> t{};
  for (int i = 0; i < 128; ++i) t[static_cast<size_t>(i)] = i;
  ok = false;
  std::istringstream ss(text);
  std::string line;
  while (std::getline(ss, line)) {
    const size_t a = line.find("note");
    const size_t eq = line.find('=');
    if (a == std::string::npos || eq == std::string::npos || line[0] == ';') continue;
    const int note = std::atoi(line.c_str() + a + 4);
    const double cents = std::atof(line.c_str() + eq + 1);
    if (note < 0 || note > 127) continue;
    t[static_cast<size_t>(note)] = cents / 100.0;  // cents from MIDI note 0
    ok = true;
  }
  return t;
}
}  // namespace

double lfoCurveAt(const Curve& c, double x, bool bankLaw) { return curveAtLaw(c, x, bankLaw); }

FxInputHook gFxInputHook = nullptr;

// The cache key of a sound's prepared data: its data without the Patch view's box places (moving
// a box changes nothing the sound needs, so it must not prepare the tables and samples again).
// The writer puts white space after the colon (`"patchPos": [`), so it is skipped here.
std::string auxKeyOf(const std::string& data) {
  const size_t at = data.find("\"patchPos\"");
  if (at == std::string::npos) return data;
  auto ws = [&](size_t i) {
    while (i < data.size() && (data[i] == ' ' || data[i] == '\n' || data[i] == '\r' || data[i] == '\t')) ++i;
    return i;
  };
  size_t e = ws(at + 10);
  if (e >= data.size() || data[e] != ':') return data;
  e = ws(e + 1);
  if (e >= data.size() || data[e] != '[') return data;
  for (int depth = 0; e < data.size(); ++e) {
    if (data[e] == '[') ++depth;
    else if (data[e] == ']' && --depth == 0) break;
  }
  if (e >= data.size()) return data;
  size_t a0 = at, a1 = e + 1;
  if (a1 < data.size() && data[a1] == ',') a1 = ws(a1 + 1);  // the field, its comma and the white space up to the next field
  else if (a0 > 0 && data[a0 - 1] == ',') --a0;
  return data.substr(0, a0) + data.substr(a1);
}

std::shared_ptr<const Aux> buildAux(const PluginState& state) {
  (void)pmaps();
  (void)factoryMips();
  (void)factoryNoises();
  (void)fft2048();
  const std::string key = auxKeyOf(state.data) + sampleCache().foldKey();
  {
    std::lock_guard<std::mutex> lk(auxMu());
    auto it = auxCache().find(key);
    if (it != auxCache().end())
      if (auto sp = it->second.lock())
        if (!sp->incomplete || sp->builtAt == sampleCache().generation()) return sp;
  }
  auto a = std::make_shared<Aux>();
  a->builtAt = sampleCache().generation();
  Model m;
  modelFromData(state.data, m);
  for (int o = 0; o < kOscs; ++o) {
    const OscData& d = m.osc[static_cast<size_t>(o)];
    OscAux& x = a->osc[static_cast<size_t>(o)];
    if (d.table == "custom" && !d.frames.empty()) {
      x.mip = buildMip(tableFromFrames(d.frames, d.tableName.empty() ? "Custom" : d.tableName));
    } else if (d.table.rfind("file:", 0) == 0) {
      auto t = loadTableFile(d.table.substr(5));
      if (t) x.mip = buildMip(t);
      else a->incomplete = true;  // K-132: a file still arriving (collab) is read once it is there
    }
    if (const std::string path = mediaFile(m, d.sample); !path.empty()) {
      x.sample = sampleCache().get(path);
      if (!x.sample) x.sample = loadSample(path);
      if (!x.sample) a->incomplete = true;
      if (x.sample) {
        for (float sl : d.slices) x.slices.push_back(static_cast<double>(sl) * static_cast<double>(x.sample->frames()));
        // spectral analysis (limited to 30 s)
        auto sp = std::make_shared<SpecSrc>();
        const Sample& s = *x.sample;
        const size_t n = std::min<size_t>(s.frames(), static_cast<size_t>(s.sampleRate * 30));
        sp->rate = s.sampleRate;
        sp->frames = n > SpecSrc::kN ? static_cast<int>((n - SpecSrc::kN) / SpecSrc::kHop) + 1 : 1;
        sp->mag.assign(static_cast<size_t>(sp->frames) * SpecSrc::kBins, 0.f);
        std::vector<cpx> buf(SpecSrc::kN), bl, br;
        const bool st = !s.mono();
        if (st) {
          bl.resize(SpecSrc::kN), br.resize(SpecSrc::kN);
          sp->magL.assign(sp->mag.size(), 0.f), sp->magR.assign(sp->mag.size(), 0.f), sp->dph.assign(sp->mag.size(), 0.f);
        }
        float peak = 1e-9f;
        for (int f = 0; f < sp->frames; ++f) {
          for (int i = 0; i < SpecSrc::kN; ++i) {
            const size_t j = static_cast<size_t>(f) * SpecSrc::kHop + static_cast<size_t>(i);
            const float v = j < n ? (s.mono() ? s.left[j] : 0.5f * (s.left[j] + s.right[j])) : 0.f;
            const float w = 0.5f - 0.5f * std::cos(static_cast<float>(kPi2) * i / SpecSrc::kN);
            buf[static_cast<size_t>(i)] = cpx(v * w, 0);
            if (st) {
              bl[static_cast<size_t>(i)] = cpx(j < n ? s.left[j] * w : 0.f, 0);
              br[static_cast<size_t>(i)] = cpx(j < n ? s.right[j] * w : 0.f, 0);
            }
          }
          fft2048().forward(buf.data());
          if (st) fft2048().forward(bl.data()), fft2048().forward(br.data());
          for (int b = 0; b < SpecSrc::kBins; ++b) {
            const size_t q = static_cast<size_t>(f) * SpecSrc::kBins + static_cast<size_t>(b);
            const float mg = std::abs(buf[static_cast<size_t>(b)]) * (4.0f / SpecSrc::kN);
            sp->mag[q] = mg;
            peak = std::max(peak, mg);
            if (st) {
              sp->magL[q] = std::abs(bl[static_cast<size_t>(b)]) * (4.0f / SpecSrc::kN);
              sp->magR[q] = std::abs(br[static_cast<size_t>(b)]) * (4.0f / SpecSrc::kN);
              sp->dph[q] = std::arg(br[static_cast<size_t>(b)] * std::conj(bl[static_cast<size_t>(b)]));
            }
          }
        }
        x.spec = sp;
      }
    }
    if (const std::string path = mediaFile(m, d.sfz); !path.empty()) {
      int skipped = 0;
      if (!parseSfz(path, x.zones, nullptr, &skipped) || skipped > 0) a->incomplete = true;
    }
    x.hasSpecFlex = d.hasSpecFlex;
    for (int r = 0; r < 4; ++r) {
      const Curve& c = d.remap[static_cast<size_t>(r)];
      if (c.empty()) {
        // defaults: 1 = S-curve, 2 = mirror ramp, 3 = soft curve, 4 = ramp
        for (int i = 0; i <= 256; ++i) {
          const double t = i / 256.0;
          double v = t;
          if (r == 0) v = t * t * (3 - 2 * t);
          else if (r == 1) v = t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t);
          else if (r == 2) v = std::sin(t * 1.5707963);
          x.remap[static_cast<size_t>(r)][static_cast<size_t>(i)] = static_cast<float>(v);
        }
      } else if (r == 0 && d.hasSpecFlex) {
        for (int i = 0; i <= 256; ++i)
          x.remap[0][static_cast<size_t>(i)] = static_cast<float>(curveAtLaw(c, static_cast<double>(i) / 256.0, true));
      } else {
        sampleCurve(c, x.remap[static_cast<size_t>(r)].data(), 257, true);
      }
    }
  }
  for (int l = 0; l < kLfos; ++l) {
    const LfoData& d = m.lfo[static_cast<size_t>(l)];
    LfoAux& x = a->lfo[static_cast<size_t>(l)];
    x.pts.assign(d.pts.begin(), d.pts.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(d.pts.size(), 128)));
    x.loop = d.loop;
    x.path.assign(d.path.begin(), d.path.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(d.path.size(), 128)));
    x.pathX.assign(d.pathX.begin(), d.pathX.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(d.pathX.size(), 128)));
    x.pathOpen = d.pathOpen;
  }
  a->factoryShapes.resize(lfoShapeNames().size());
  for (size_t i = 1; i < lfoShapeNames().size(); ++i) a->factoryShapes[i] = lfoFactoryShape(static_cast<int>(i));
  sampleCurve(m.velo, a->velo.data(), 129, true);
  sampleCurve(m.note, a->note.data(), 129, true);
  for (int s = 0; s < kModSlots; ++s) {
    a->hasModCurve[static_cast<size_t>(s)] = !m.modCurve[static_cast<size_t>(s)].empty();
    a->hasAuxCurve[static_cast<size_t>(s)] = !m.auxCurve[static_cast<size_t>(s)].empty();
    sampleCurve(m.modCurve[static_cast<size_t>(s)], a->modCurve[static_cast<size_t>(s)].data(), 65, true);
    sampleCurve(m.auxCurve[static_cast<size_t>(s)], a->auxCurve[static_cast<size_t>(s)].data(), 65, true);
  }
  a->busLinks = m.busLinks;
  for (int s = 0; s < kFxSlots; ++s) {
    const FxExtra& e = m.fxExtra[static_cast<size_t>(s)];
    Curve da = e.shapeA.empty() ? Curve{{0, 0, 0}, {0.5f, 0.5f, 0}, {1, 1, 0.5f}} : e.shapeA;
    Curve db = e.shapeB.empty() ? da : e.shapeB;
    sampleCurve(da, a->shapeA[static_cast<size_t>(s)].data(), 257, true);
    sampleCurve(db, a->shapeB[static_cast<size_t>(s)].data(), 257, true);
    if (!e.ir.empty() && e.ir.rfind("factory:", 0) != 0)
      if (const std::string path = mediaFile(m, e.ir); !path.empty()) {
        a->irFile[static_cast<size_t>(s)] = loadSample(path);
        if (!a->irFile[static_cast<size_t>(s)]) a->incomplete = true;
      }
  }
  if (const std::string path = mediaFile(m, m.noiseFile); !path.empty()) {
    a->noiseFile = loadSample(path);
    if (!a->noiseFile) a->incomplete = true;
  }
  if (!m.tuning.empty()) a->tuning = parseTun(m.tuning, a->hasTuning);
  else
    for (int i = 0; i < 128; ++i) a->tuning[static_cast<size_t>(i)] = i;
  a->model = std::move(m);
  std::lock_guard<std::mutex> lk(auxMu());
  auto& c = auxCache();
  for (auto it = c.begin(); it != c.end();) it = it->second.expired() ? c.erase(it) : std::next(it);
  c[key] = a;
  return a;
}

// ================================================================== the generator
namespace {

constexpr int kCtl = 16;             // control period (base-rate samples)
constexpr int kVoices = kMaxVoices + 8;  // extra slots for voices fading out after a steal
constexpr int kMaxOs = 4;

// Alternating unison mix (J-201, measured per voice on held notes against the reference):
// level per channel against a single voice, by blend in 0.1 steps, before the voice-count
// level. The centre voice fades as the blend rises; the side voices rise from silence and
// overtake it above about 0.6 blend.
constexpr float kAltCentre[11] = {1.f, 1.f, 0.977f, 0.955f, 0.912f, 0.861f, 0.804f, 0.733f, 0.646f, 0.550f, 0.447f};
constexpr float kAltSide[11] = {0.f, 0.11f, 0.234f, 0.385f, 0.572f, 0.794f, 1.023f, 1.245f, 1.413f, 1.496f, 1.479f};
constexpr float kAltPair = 2.53f;  // an even count's two middle voices (+8 dB over an odd centre)
float uniTab(const float (&t)[11], float blend) {
  const float x = std::clamp(blend, 0.f, 1.f) * 10.f;
  const int i = std::min(9, static_cast<int>(x));
  return t[i] + (t[i + 1] - t[i]) * (x - static_cast<float>(i));
}

// 2x decimator (31-tap halfband)
struct Decim {
  static constexpr int L = 31;
  float z[2 * L] = {};
  int p = 0;
  int zrun = 0;  // zero samples in a row just pushed (2 L of them: the history is all zero)
  bool quiet() const { return zrun >= 2 * L; }
  static const float* taps() {
    static const float* h = [] {
      static float t[L];
      double s = 0;
      for (int i = 0; i < L; ++i) {
        const int k = i - (L - 1) / 2;
        const double sinc = k == 0 ? 0.5 : std::sin(3.14159265358979 * k * 0.5) / (3.14159265358979 * k);
        const double w = 0.42 - 0.5 * std::cos(kPi2 * i / (L - 1)) + 0.08 * std::cos(2 * kPi2 * i / (L - 1));
        t[i] = static_cast<float>(sinc * w);
        s += t[i];
      }
      for (float& v : t) v = static_cast<float>(v / s);
      return t;
    }();
    return h;
  }
  float push2(float a, float b) {  // two input samples -> one output
    const float* h = taps();
    z[p] = z[p + L] = a;
    p = (p + 1) % L;
    z[p] = z[p + L] = b;
    p = (p + 1) % L;
    zrun = a == 0 && b == 0 ? std::min(zrun + 2, 4 * L) : 0;
    float acc = 0;
    for (int i = 0; i < L; ++i) acc += h[i] * z[p + i];
    return acc;
  }
  void reset() {
    std::fill(z, z + 2 * L, 0.f);
    p = 0;
    zrun = 0;
  }
};

// K-398: the imported law's 2x decimator, a polyphase all-pass half-band (elliptic design, kN first-order
// sections in z^-2 split over two paths). Measured on the source against its own 1x render (saws at keys
// 36 / 40, 48 kHz): flat to 23 kHz, -4.4 dB at 24.06 kHz, -50 dB at 25.05 kHz, under -85 dB beyond 26 kHz, and
// a phase delay of 3.7 output samples rising to 4.2 at 15.7 kHz (the FIR above is 7 flat, 3.3 later, and lets
// 24 .. 31 kHz fold back at -6 .. -48 dB).
struct DecimAp {
  static constexpr int kN = 16;
  static constexpr double kTb = 0.082;
  double xs[kN] = {}, ys[kN] = {};
  int zrun = 0;
  bool quiet() const { return zrun >= 128; }
  static const double* coefs() {
    static const double* c = [] {
      static double t[kN];
      double k = std::tan((1 - kTb * 2) * 3.14159265358979 / 4);
      k *= k;
      const double kk = std::pow(1 - k * k, 0.25);
      const double e = 0.5 * (1 - kk) / (1 + kk), e4 = e * e * e * e;
      const double q = e * (1 + e4 * (2 + e4 * (15 + 150 * e4)));
      const int order = kN * 2 + 1;
      for (int i = 0; i < kN; ++i) {
        double num = 0, den = 0;
        for (int j = 0; j < 24; ++j)
          num += (j & 1 ? -1 : 1) * std::pow(q, j * (j + 1)) * std::sin((2 * j + 1) * (i + 1) * 3.14159265358979 / order);
        for (int j = 1; j < 24; ++j) den += (j & 1 ? -1 : 1) * std::pow(q, j * j) * std::cos(2 * j * (i + 1) * 3.14159265358979 / order);
        const double ww = 2 * std::pow(q, 0.25) * num / (1 + 2 * den), w2 = ww * ww;
        const double x = std::sqrt((1 - w2 * k) * (1 - w2 / k)) / (1 + w2);
        t[i] = (1 - x) / (1 + x);
      }
      return t;
    }();
    return c;
  }
  float push2(float a, float b) {  // two input samples -> one output (path 0 takes the later one)
    const double* c = coefs();
    double p0 = b, p1 = a;
    for (int i = 0; i < kN; i += 2) {
      const double y = c[i] * (p0 - ys[i]) + xs[i];
      xs[i] = p0, ys[i] = y, p0 = y;
    }
    for (int i = 1; i < kN; i += 2) {
      const double y = c[i] * (p1 - ys[i]) + xs[i];
      xs[i] = p1, ys[i] = y, p1 = y;
    }
    zrun = a == 0 && b == 0 ? std::min(zrun + 2, 128) : 0;
    const double out = 0.5 * (p0 + p1);
    return static_cast<float>(std::fabs(out) < 1e-30 ? 0.0 : out);
  }
  void reset() {
    std::fill(xs, xs + kN, 0.0);
    std::fill(ys, ys + kN, 0.0);
    zrun = 0;
  }
};

struct EnvState {
  int stage = 0;  // 0 idle, 1 attack, 2 hold, 3 decay, 4 sustain, 5 release, 6 delay (Vital)
  double level = 0, from = 0, to = 0, t = 0, dt = 0, k = 0, ek = 1, mul = 1, norm = 1;
  double secs = 0;  // time in stage
  double time = 0;  // the stage's length (s) its rate was set from
};
struct EnvSet {
  double a = 0, h = 0, d = 0, s = 1, r = 0, ca = 50, cd = 50, cr = 50, start = 0, end = 0;
  bool steep = false;  // the source's curve law (T_EnvLaw)
  double delay = 0;    // K-427: Vital pre-attack delay (seconds)
  bool vital = false;  // K-427: Vital exact powerScale shaping
  double pa = 0, pd = 0, pr = 0;
};
// Stage curve constant from a curve knob (0..100, 50 = straight). Plasma's own law is k = 8 c (c = -1..1).
// J-203a, measured on the reference (0.3 s attack, decay to zero and release, curves 0..100 in steps of
// 10, fitted with the same exponential stage shape): k = 9.5 atanh(c) for all three stages (fitted
// k at curve 60 / 70 / 80 / 90: 2.0 / 4.0 / 6.5 / 10.3; at 40 / 30 / 20 / 10: -2.2 / -4.2 / -6.7 / -10.9;
// at the ends about +-40 to 50, nearly a step). Its knob default is 60, not Plasma's 66.6.
// J-203m: the source's stage shape is the segment bend family: with q = curve / 100,
// s = 4 q^3 (q <= 0.5) or 1 - 4 (1 - q)^3 and k = 2 ln(s / (1 - s)) (within 0.3 of the 9.5 atanh fit
// over 60..90, steeper at the ends; verified against the reference's output).
using graph::stageK;  // K-538: shared with the Envelopes page's graph (plasma_graph.h)
void envStage(EnvState& e, int stage, const EnvSet& p, double srv) {
  e.stage = stage;
  e.t = 0;
  e.secs = 0;
  e.from = e.level;
  double time = 0, k = 0;
  switch (stage) {
    case 6: time = p.delay, k = 0, e.to = p.start; break;
    case 1: time = p.a, k = p.vital ? p.pa : stageK(p.ca, p.steep), e.to = 1; break;
    case 2: time = p.h, k = 0, e.to = 1; break;
    case 3: time = p.d, k = p.vital ? p.pd : stageK(p.cd, p.steep), e.to = p.s; break;
    case 4: e.to = p.s; e.dt = 0; return;
    case 5: time = p.r, k = p.vital ? p.pr : stageK(p.cr, p.steep), e.to = p.end; break;
    default: e.to = 0, e.dt = 0; return;
  }
  e.time = time;
  e.dt = time <= 1e-5 ? 1.0 : 1.0 / (time * srv);
  e.k = k;
  if (p.vital || std::fabs(e.k) < 1e-4) {
    if (!p.vital) e.k = 0;
    e.mul = 1;
    e.ek = 1;
    e.norm = 1;
  } else {
    e.ek = 1;
    e.mul = std::exp(-e.k * e.dt);
    e.norm = 1.0 / (1.0 - std::exp(-e.k));
  }
}
// A stage time that changes during the stage (modulation) keeps the level: the stage continues
// from the same point of its curve at the new rate (fitted and verified against the reference's output with a macro on the attack time).
inline void envRetime(EnvState& e, const EnvSet& p, double srv) {
  double time;
  switch (e.stage) {
    case 6: time = p.delay; break;
    case 1: time = p.a; break;
    case 2: time = p.h; break;
    case 3: time = p.d; break;
    case 5: time = p.r; break;
    default: return;
  }
  if (e.stage == 3) e.to = p.s;  // the decay heads for the sustain level as it is now
  if (std::fabs(time - e.time) <= 1e-9 * (1.0 + time)) return;
  e.time = time;
  e.dt = time <= 1e-5 ? 1.0 : 1.0 / (time * srv);
  if (!p.vital && e.k != 0) e.mul = std::exp(-e.k * e.dt);
}
inline void envTick(EnvState& e, const EnvSet& p, double srv, bool held) {
  if (e.stage == 0 || e.stage == 4) {
    if (e.stage == 4) e.level = p.s;
    return;
  }
  e.t += e.dt;
  e.secs += 1.0 / srv;
  double shape;
  if (p.vital) {
    const double u = std::min(1.0, e.t);
    shape = (e.stage == 2 || e.stage == 6) ? u : vitalPowerScale(u, e.k);
  } else if (e.k == 0) {
    shape = std::min(1.0, e.t);
  } else {
    e.ek *= e.mul;
    shape = std::min(1.0, (1.0 - e.ek) * e.norm);
  }
  e.level = e.from + (e.to - e.from) * shape;
  if (e.t >= 1.0) {
    e.level = e.to;
    if (e.stage == 6) envStage(e, 1, p, srv);
    else if (e.stage == 1) envStage(e, p.h > 1e-5 ? 2 : 3, p, srv);
    else if (e.stage == 2) envStage(e, 3, p, srv);
    else if (e.stage == 3) envStage(e, held ? 4 : 5, p, srv);
    else if (e.stage == 5) e.stage = 0, e.level = p.end;
  }
}

struct LfoState {
  double phase = 0, envStart = 0, t = 0, out = 0, outR = 0, y = 0, sm = 0, smR = 0, smY = 0, sh = 0;
  double read = 0;  // K-538: the shape position read last (the editors' dot)
  double lx = 0.1, ly = 0, lz = 0;  // chaos
  bool done = false, smInit = false, shInit = false;
  int cycles = 0;
  uint32_t rng = 1;
};

struct VitalRandState {
  double phase = 0, val = 0, valR = 0;
  double prev = 0.5, next = 0.5, prevR = 0.5, nextR = 0.5;
  double lx = 0.1, ly = 0.0, lz = 0.0;
  uint32_t rng = 1;
};

// Settings of a note for one control period (computed on the control grid).
struct Ctl {
  OscSet os[kOscs];
  float lev[5] = {}, pl[5] = {}, pr[5] = {};
  bool subOn = false, noiseOn = false;
  int subShape = 0;
  bool subLaw = false;
  double subInc = 0;
  const NoiseSrc* nsrc = nullptr;
  const Sample* nfile = nullptr;
  double nRate = 1;
  bool nOne = false;
  float nColor = 0;
  bool nTone = false;
  bool nGeiger = false;
  bool nWhite = false;
  bool nLinear = false;  // K-398: the imported noise reads its file by Hermite interpolation (slower reads)
  float nGeigerColor = 0.5f;
  float nTk[5] = {};  // noise tone filter b0 b1 b2 a1 a2
  int dest[kRoutes] = {};
  bool raw[kRoutes] = {};  // the route's output skips ENV 1 (filter feeds still pass the filter)
  float bal2[kRoutes] = {}, b1[kRoutes] = {}, b2[kRoutes] = {};
  bool fOn[kFilters] = {};
  float fMix[kFilters] = {}, fLev[kFilters] = {};
  int serial = 0;
  float amp = 0;
  EnvSet es[kEnvs] = {};
  EnvSet vitalEs[2] = {};
  bool menvOn[kOscs] = {};
};

struct Note {
  Ctl ctl;
  bool hasCtl = false;
  bool active = false, held = false, stealing = false;
  uint32_t id = 0;
  int key = 60, chan = 0;
  double pitch = 60, glideFrom = 60, glideTarget = 60, glideLeft = 0, glideTotal = 0;
  bool glideLinear = false;  // K-144: a host glide (slide note, bend line): straight, not on the porta curve
  float vel = 0.8f, relVel = 0.5f;
  VoiceVel vv;  // GitHub #87: a slide note's velocity glide (1 without one)
  NoteProps props;
  uint64_t age = 0;
  int index = 0;
  float rnd1 = 0, rnd2 = 0, rndDisc = 0, alt1 = 0, alt2 = 0;
  VoiceStep vc{};
  float rndPan = 0, rndDet = 0, rndCut = 0, rndEnv = 0;
  float uniRand[kOscs][kMaxUnison] = {};
  EnvState env[kEnvs];
  EnvState vitalEnv[2];          // K-427: Vital env_5 and env_6
  VitalRandState vrand[4];       // K-427: Vital random_1..4 generators
  LfoState lfo[kLfos];
  OscVoice osc[kOscs];
  SubVoice sub;
  NoiseVoice noise;
  std::unique_ptr<Filter> f1, f2;
  float off[kModSlots] = {};     // modulation offset per destination slot (normalized, L / mono)
  float offR[kModSlots] = {};    // K-427: right-channel modulation offset (stereo LFO / stereo mod)
  float vOff[16] = {};           // K-427: Vital-only extension mod destinations
  float slew[kModSlots] = {};    // per matrix slot smoothing
  float modOut[kModSlots] = {};
  float last[8] = {};           // previous outputs: osc A, B, C, noise, sub, F1, F2, (unused)
  float lastUni[kOscs][kMaxUnison] = {};
  int lastUniN[kOscs] = {1, 1, 1};
  float fade = 1, fadeStep = 0;
  float ampPrev = 0;
  bool ampSnap = false;  // the first chunk sets ampPrev to its target (imported voices start at their gain)
  double scan[kOscs] = {};
  double livePh[kOscs] = {};    // K-485: the initial phase (with its routes) last applied to each oscillator
  double phTgt[kOscs] = {};     // K-485: the routed initial phase at the last control (the target livePh follows)
  bool phGlide[kOscs] = {};     // K-485: livePh is gliding toward phTgt after a jump of its source
  float menv[kOscs] = {};       // multisample envelope level
  int menvStage[kOscs] = {};
  double menvT[kOscs] = {};     // seconds in the current delay / hold stage
  float polyAT = 0;
  VoiceExpr vx;  // K-99: per-voice MPE pressure & timbre expression (isolated per voice)
  bool legatoStart = false;
  int clipSlot = -1, clipNote = -1;
  double clipAge = 0.0;
  float exprGain = 1.f;
  double exprPitch = 0.0;
  // pay for what you use: an LFO or envelope nothing links to is not computed; its clock waits
  // here (seconds / samples) and it catches up when a link reads it
  double lfoLag[kLfos] = {};
  int envLag[kEnvs] = {};
  uint32_t retrigHi = 0;        // K-398: latched high states for matrix-driven RetriggerState targets
};

class PlasmaGen final : public Generator {
 public:
  PlasmaGen() {
    for (auto& n : notes_) {
      n.f1 = std::make_unique<Filter>();
      n.f2 = std::make_unique<Filter>();
    }
    for (auto& b : vbuf_) b.assign(static_cast<size_t>(kCtl * kMaxOs), 0.f);
    for (auto& g : gainRamp_) g.assign(static_cast<size_t>(kCtl * kMaxOs), 0.f);
    base_.assign(kParamCount, 0.f);
    destOf_.assign(kParamCount, -1);
    for (auto& g : goff_) g = 0;
    scaleBuf_.reserve(16);
    ownScale_.reserve(16), songScaleA_.reserve(16), songScaleB_.reserve(16);  // K-477 H5
    held_.reserve(80);
    fxOrder_.reserve(kFxSlots + 4);
    for (auto& r : retired_) r.store(nullptr);
    pending_.store(nullptr);
    for (auto& l : globalLfo_) l.rng = 0x51ed27u;
    for (float& y : chanY_) y = 0.5f;  // neutral MPE slide Y before any CC74 arrives
    // free-running phases before the first note ends: unison voices already apart
    // (all at zero, a wide unison would start as one loud click)
    for (int o = 0; o < kOscs; ++o)
      for (int u = 0; u < kMaxUnison; ++u) {
        const double x = static_cast<double>(u) * 0.6180339887498949 + static_cast<double>(o) * 0.2360679774997897;
        phaseMem_[o][u] = u == 0 ? 0.0 : x - std::floor(x);
      }
  }
  ~PlasmaGen() override {
    delete pending_.exchange(nullptr);
    for (auto& r : retired_) delete r.exchange(nullptr);
    delete bank_;
    delete parkedBank_;
  }

  bool active() const override {
    for (const auto& n : notes_)
      if (n.active) return true;
    if (runMask_ != 0 && playing_) return true;  // launched clips follow the song
    for (const auto& sp : spanClip_)
      if (sp.active()) return true;
    // an effect tail (or the gap before an echo) sounds until the sleep check has heard its whole hold
    // (quiet: quietFrames_ counts; offline or with sleep not allowed it stays 0 and tailLeft_ alone tells)
    if (!asleep_ && quietFrames_ > 0 && quietFrames_ < holdFrames_) return true;
    return tailLeft_ > 0 || arp_.held() || clip_.active();
  }
  bool supportsGlide() const override { return true; }
  bool handlesNotePan() const override { return true; }
  int displayStep() const override { return live_.arpStep.load(std::memory_order_relaxed); }
  void setMidiOut(MidiOutRing*) override {}

  void prepareHost(const PluginState& state, double sampleRate) override {
    for (auto& r : retired_) delete r.exchange(nullptr);
    auto aux = buildAux(state);
    // signature: rate + slot types + convolve inputs
    std::string sig = std::to_string(static_cast<int>(sampleRate)) + "|" + std::to_string(reinterpret_cast<uintptr_t>(aux.get()));
    for (int s = 0; s < kFxSlots; ++s) {
      const int k = fxP(s, X_Type);
      const int t = k < static_cast<int>(state.params.size()) ? static_cast<int>(std::lround(state.params[static_cast<size_t>(k)])) : 0;
      sig += "," + std::to_string(t);
      if (t == FxConvolve) {
        const int ki = fxParamIndex(FxConvolve, "kParamIr"), ks = fxParamIndex(FxConvolve, "kParamSize"), km = fxParamIndex(FxConvolve, "kParamMinPhase");
        // the imported law shapes the impulse itself, so its attack, decay and damping rebuild it too
        const int ka = fxParamIndex(FxConvolve, "kParamAttack"), kd = fxParamIndex(FxConvolve, "kParamDecay");
        const int kp = fxParamIndex(FxConvolve, "kParamDamping"), kl = fxParamIndex(FxConvolve, "glLaw");
        auto val = [&](int q) {
          const int kk = fxP(s, X_P0 + q);
          return kk < static_cast<int>(state.params.size()) ? state.params[static_cast<size_t>(kk)] : 0.f;
        };
        for (int q : {ki, ks, km, kl}) sig += ":" + std::to_string(val(q));
        if (val(kl) >= 0.5f)
          for (int q : {ka, kd, kp}) sig += ":" + std::to_string(val(q));
      }
    }
    if (sig == bankSig_) return;
    bankSig_ = sig;
    auto bank = makeFxBank(state, aux.get(), sampleRate);
    delete pending_.exchange(bank.release());
    hostAux_ = aux;  // keeps the IR / curves alive for the bank
  }

  bool sleeping() const { return asleep_; }
  void allowSleep(bool on) { sleepAllowed_ = on; }
  void* liveData() { return &live_; }
  struct Live {
    std::atomic<int> voices{0}, arpStep{-1};
    mutable std::atomic<uint32_t> views{0};  // counted by liveView (the editor reads the displays)
    std::atomic<float> oscPos[kOscs], env[kEnvs], envTime[kEnvs], envProg[kEnvs], lfo[kLfos], lfoPh[kLfos], lfoRd[kLfos], fx[kFxSlots], outL{0}, outR{0}, mod[kModSlots], cut[kFilters];
    std::atomic<int> envStage[kEnvs], oscOn[kOscs];
    std::atomic<double> clipPos{-1};
    std::atomic<float> src[SourceCount];  // every modulation source's output (lead note / global)
    Live() {
      for (auto& v : src) v.store(0);
      for (auto& v : oscPos) v.store(0);
      for (auto& v : env) v.store(0);
      for (auto& v : envTime) v.store(0);
      for (auto& v : envProg) v.store(0);
      for (auto& v : lfo) v.store(0);
      for (auto& v : lfoPh) v.store(0);
      for (auto& v : lfoRd) v.store(0);
      for (auto& v : fx) v.store(0);
      for (auto& v : mod) v.store(0);
      for (auto& v : cut) v.store(0);
      for (auto& v : envStage) v.store(0);
      for (auto& v : oscOn) v.store(0);
    }
  };
  const Live& live() const { return live_; }
  std::atomic<int> previewKey_{-1}, previewOff_{-1};
  // clip recording (editor): single-producer ring read by the UI
  std::atomic<bool> recording_{false};
  static constexpr uint32_t kRecRing = 256;
  std::array<RecordedEvent, kRecRing> recRing_{};
  std::atomic<uint32_t> recWrite_{0};
  void recPush(int key, float vel, bool on) {
    const uint32_t w = recWrite_.load(std::memory_order_relaxed);
    recRing_[w % kRecRing] = {key, vel, on, recClock_, beat_, playing_};
    recWrite_.store(w + 1, std::memory_order_release);
  }

 protected:
  void onNoteOn(uint32_t id, double pitch, float velocity) override { noteIn(id, pitch, velocity, NoteProps{}, true); }
  void onNoteOnEx(uint32_t id, double pitch, float velocity, const NoteProps& props) override { noteIn(id, pitch, velocity, props, true); }
  void onNoteOff(uint32_t id) override { noteOutId(id); }
  void onGlide(uint32_t id, double pitch, double seconds) override {
    for (auto& n : notes_)
      if (n.active && n.id == id) startGlide(n, pitch, seconds), n.glideLinear = true;
  }
  bool perVoiceVelocity() const override { return true; }  // GitHub #87: each note's own level
  // K-144: the wheel bends through the instrument's own range (never twice).
  bool handlesPitchBend() const override { return true; }
  // K-99: per-voice MPE pressure and timbre response (no cross-voice bleed).
  bool perVoiceExpression() const override { return true; }
  void onMidi(uint8_t status, uint8_t d1, uint8_t d2) override {
    const int type = status & 0xF0, ch = status & 0x0F;
    if (type == 0xE0) {
      const float v = (static_cast<float>((d2 << 7) | d1) - 8192.f) / 8192.f;
      if (mpe() && ch != 0) chanBend_[ch] = v;
      else wheel_ = v;
    } else if (type == 0xB0) {
      if (d1 == 1) modWheel_ = d2 / 127.f, hasModWheel_ = true;
      else if (d1 == 74) chanY_[ch] = d2 / 127.f;
      else if (d1 == 64) sustain_ = d2 >= 64;
      else if (d1 == 123 || d1 == 120) onAllOff();
    } else if (type == 0xD0) {
      if (mpe() && ch != 0) chanZ_[ch] = d1 / 127.f;
      else pressure_ = d1 / 127.f;
    } else if (type == 0xA0) {
      for (auto& n : notes_)
        if (n.active && n.key == d1) n.polyAT = d2 / 127.f;
    }
  }
  void onAllOff() override {
    for (auto& n : notes_)
      if (n.active) release(n);
    held_.clear();
    arp_.allOff();
    clip_.reset();
    for (auto& sp : spanClip_) sp.reset();
    for (auto& rc : runClip_) rc.reset();
    for (auto& h : idKeys_) h.first = 0;
    heldExternal_ = 0;
    recIds_ = {};
  }
  void onKill() override {
    for (auto& n : notes_) n.active = false;
    held_.clear();
    arp_.reset();
    clip_.reset();
    for (auto& sp : spanClip_) sp.reset();
    for (auto& rc : runClip_) rc.reset();
    for (auto& h : idKeys_) h.first = 0;
    heldExternal_ = 0;
    recIds_ = {};
    tailLeft_ = 0;
    for (int l = 0; l < kLfos; ++l) lastPolyLfo_[l] = lastPolyLfoY_[l] = 0.f;
    for (auto& d : decim_) d.reset();
    for (auto& d : decimAp_) d.reset();
    if (bank_)
      for (auto& u : bank_->unit)
        if (u) fxReset(*u);
  }

  void configure(const PluginState& state, const ChannelAux& aux, const ProcessContext& ctx) override {
    aux_ = dynamic_cast<const Aux*>(aux.custom.get());
    if (aux_ && (aux_->model.arpActive != lastArpActive_ || aux_->model.clipActive != lastClipActive_)) {
      // the editor picked another slot: it wins over the trigger octave
      lastArpActive_ = aux_->model.arpActive, lastClipActive_ = aux_->model.clipActive;
      arpSel_ = clipSel_ = -1;
    }
    sr_ = ctx.sampleRate;
    tempo_ = ctx.tempo > 1 ? ctx.tempo : 120;
    playing_ = ctx.playing;
    beat_ = ctx.ppq > 0 ? ctx.tick / ctx.ppq : 0;
    harmony_ = ctx.harmony, harmonyCount_ = ctx.harmonyCount, ppq_ = ctx.ppq > 0 ? ctx.ppq : 96;  // K-477 H5 (this call only)
    bool bankChanged = false;
    if (FxBank* b = pending_.exchange(nullptr)) {
      bankChanged = true;
      FxBank* old = bank_;
      bank_ = b;
      if (old) {
        bool parked = false;
        for (auto& r : retired_) {
          FxBank* expected = nullptr;
          if (r.compare_exchange_strong(expected, old)) {
            parked = true;
            break;
          }
        }
        if (!parked) parkedBank_ = old;  // freed with the generator
      }
    }
    const auto& p = state.params;
    const size_t n = std::min(p.size(), static_cast<size_t>(kParamCount));
    std::copy(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(n), base_.begin());
    const float gmw = G(G_ModWheel);
    if (gmw != lastGModWheel_) {
      lastGModWheel_ = gmw;
      hasModWheel_ = false;
    }
    // the matrix and the idle sleep's hold only change with the parameters, the effect bank or the data
    const bool same = !bankChanged && aux_ == lastAux_ && n == lastN_ &&
                      std::memcmp(lastParams_.data(), p.data(), n * sizeof(float)) == 0;
    offline_ = ctx.offline;
    if (!same || offline_ || !sleepAllowed_) wake();
    os_ = G(G_Quality) >= 1.5f ? 4 : G(G_Quality) >= 0.5f ? 2 : 1;
    // K-398: an imported patch renders its highest quality exactly as the 2x one (bit-identical in the
    // source at 48 kHz) and decimates through the source's all-pass half-band
    const bool lawDec = G(tailP(T_OscLaw)) >= 0.5f && os_ > 1;
    if (lawDec) os_ = 2;
    if (os_ != prevOs_ || lawDec != lawDec_) {
      for (auto& d : decim_) d.reset();
      for (auto& d : decimAp_) d.reset();
      prevOs_ = os_, lawDec_ = lawDec;
    }
    srv_ = sr_ * os_;
    // K-535 (A1): the per-note expression response runs inside the oversampled voice: its ~5 ms smoothing and
    // 1.5 kHz brightness shelf are set for that rate (Generator::process sets them for the base rate).
    vxCoefOs_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.005 * srv_)));
    vxShelfOs_ = static_cast<float>(1.0 - std::exp(-2.0 * 3.14159265358979 * 1500.0 / srv_));
    if (!same || !matrixBuilt_) {
      std::copy(p.begin(), p.begin() + static_cast<std::ptrdiff_t>(n), lastParams_.begin());
      lastN_ = n, lastAux_ = aux_;
      buildMatrix();
      matrixBuilt_ = true;
    }
    // scale for the arp / porta (Key + Scale)
    ownScale_.clear();
    for (int s : scaleSteps(static_cast<int>(G(G_Scale)))) ownScale_.push_back(s);
    // K-477 H5: Key from the song: the oscillators' scale steps follow the key at the block start, the arp
    // the key at each control period (and a change inside it from its sample, runSequencers)
    followSong_ = G(tailP(T_KeyFrom)) >= 0.5f && harmony_;
    const HarmonySpan* ksp = followSong_ ? harmonySpanAt(harmony_, harmonyCount_, ctx.tick) : nullptr;
    if (ksp && ksp->hasKey()) keySteps(*ksp, scaleBuf_);
    else scaleBuf_.assign(ownScale_.begin(), ownScale_.end());
    // editor previews
    const int pk = previewKey_.exchange(-1);
    if (pk >= 0) noteIn(0xFFFF0000u | static_cast<uint32_t>(pk), pk, 0.8f, NoteProps{}, true);
    const int po = previewOff_.exchange(-1);
    if (po >= 0) noteOutId(0xFFFF0000u | static_cast<uint32_t>(po));
  }

  // K-142: at rest its idle render runs on unheard (packs/rest_render.h), so the next note
  // finds every free-running part where it would have been.
  void rested(int n) override { packs::restRender(n, [this](float* l, float* r, int m) { render(l, r, m); }); }
  void render(float* L, float* R, int n) override {
    if (!aux_) return;
    // the editor reads the live data (liveView): asleep, the unrouted LFOs and displays keep moving for it
    const uint32_t views = live_.views.load(std::memory_order_relaxed);
    if (views != seenViews_) seenViews_ = views, viewLeft_ = static_cast<int>(sr_ * 0.5);
    else viewLeft_ = std::max(0, viewLeft_ - n);
    const bool viewed = viewLeft_ > 0;
    viewed_ = viewed;
    for (auto& nt : notes_)  // GitHub #87: each note's velocity glide, from this render's first sample
      if (nt.active) {
        const uint32_t seq = nt.vv.seq;
        velVoice(nt.vv, nt.id);
        if (nt.vv.seq != seq && os_ > 1) {  // the voices run oversampled: the ramp in their samples
          nt.vv.left *= os_, nt.vv.delay *= os_;
          nt.vv.step /= os_;
        }
      }
    // control periods on an absolute grid: the result does not depend on the host block size
    for (int pos = 0; pos < n;) {
      const bool grid = ctlLeft_ <= 0;
      if (grid) {
        ctlLeft_ = kCtl;
        runSequencers(kCtl);  // sequencer events land on the control grid
      }
      const int m = std::min(ctlLeft_, n - pos);
      if (asleep_ && busy()) wake();  // a note (played or from a sequencer) wakes it in this chunk
      if (asleep_) idleChunk(m, grid, ctlLeft_);
      else renderChunk(L + pos, R + pos, m, grid, ctlLeft_);
      beat_ += m / sr_ * tempo_ / 60.0;
      recClock_ += m / sr_ * tempo_ / 60.0;
      ctlLeft_ -= m;
      pos += m;
    }
    // the editor's displays: every block while it reads them or while awake; asleep and unseen,
    // the values stay as published in the block the sleep began
    if (!asleep_ || viewed || !publishedAsleep_) publishLive();
    publishedAsleep_ = asleep_;
  }

  int takeMidiOut(MidiOutEvent* out, int max) override {
    const int c = std::min(midiCount_, max);
    for (int i = 0; i < c; ++i) out[i] = midiOut_[i];
    midiCount_ = 0;
    return c;
  }

 private:
  // ---------------------------------------------------------------- params
  float G(int k) const { return base_[static_cast<size_t>(k)]; }
  bool mpe() const { return G(G_MpeOn) >= 0.5f; }
  // value of k with the note's modulation
  float V(const Note* nt, int k) const {
    const int d = destOf_[static_cast<size_t>(k)];
    const float b = base_[static_cast<size_t>(k)];
    if (d < 0) return b;
    const float off = nt ? nt->off[d] : goff_[d];
    if (off == 0) return b;
    const PMap& pm = pmaps()[static_cast<size_t>(k)];
    if (cubeDest_[static_cast<size_t>(d)] == 1) {  // Imported matrix law: the offset lands on the source's knob (value = knob^3)
      const float c = std::clamp(std::cbrt(std::max(0.f, toNorm(pm, b))) + off, 0.f, 1.f);
      return fromNorm(pm, c * c * c);
    }
    if (cubeDest_[static_cast<size_t>(d)] == 4) {
      // K-485, imported matrix law on a whole-number knob (octave, semitones): the modulated knob position picks one
      // of the knob's values through equal-width bins (n values: value = lo + min(n - 1, floor(pos x n))), measured
      // on octave / semitone / sub octave routes from a constant source and an LFO (steps at 0.44 / 1.33 / 2.22 /
      // 3.11 octaves of offset, not at the halfway points)
      const float steps = pm.hi - pm.lo + 1.f;
      const float pos = std::clamp(toNorm(pm, b) + off, 0.f, 1.f);
      return pm.lo + std::min(steps - 1.f, std::floor(pos * steps));
    }
    if (cubeDest_[static_cast<size_t>(d)] == 3)  // time scaling on the source's knob: logarithmic 10%..1000% (2 decades across full range)
      return std::clamp(b * std::pow(10.0f, 2.0f * off), 0.1f, 10.0f);
    if (cubeDest_[static_cast<size_t>(d)] == 2) {  // compressor makeup on the source's knob: gain = 1 + 30.62 knob^2
      static const int mk = fxParamIndex(FxComp, "kParamMakeup");
      const double g = fxPlain(FxComp, mk, static_cast<double>(b));
      const double c = std::clamp(std::sqrt(std::max(0.0, g - 1.0) / 30.62) + static_cast<double>(off), 0.0, 1.0);
      return static_cast<float>(fxNorm(FxComp, mk, 1.0 + 30.62 * c * c));
    }
    return fromNorm(pm, toNorm(pm, b) + off);
  }
  float GV(int k) const { return V(lead_, k); }
  // voice amp gain; Imported matrix law: the offset adds to the linear gain (2 per full amount), unclamped and signed
  float ampGain(const Note* nt) const {
    const int d = destOf_[static_cast<size_t>(G_Amp)];
    if (!modLaw_ || d < 0) return static_cast<float>(busGain(V(nt, G_Amp)));
    const float off = nt ? nt->off[d] : goff_[d];
    return std::clamp(static_cast<float>(busGain(G(G_Amp))) + 2.f * off, -8.f, 8.f);
  }

  // destinations whose source knob is curved as value = knob^3 (Imported matrix law, J-203g)
  bool cubeKnob(int dst) const {
    if (dst >= kRouteBase && dst < kRouteBase + kRoutes * R_Count) {
      const int p = (dst - kRouteBase) % R_Count;
      return p == R_Bus1 || p == R_Bus2;
    }
    if (dst >= kFxBase && dst < kFxBase + kFxSlots * X_Count) {
      const int s = (dst - kFxBase) / X_Count, p = (dst - kFxBase) % X_Count - X_P0;
      static const int utilWidth = fxParamIndex(FxUtility, "kParamWidth");
      return p >= 0 && p == utilWidth && std::lround(G(fxP(s, X_Type))) == FxUtility;
    }
    return false;
  }
  // the compressor's makeup gain: the source's knob reads 1 + 30.62 knob^2 (fitted and verified
  // against the reference's output under modulation)
  bool squareKnob(int dst) const {
    if (dst < kFxBase || dst >= kFxBase + kFxSlots * X_Count) return false;
    const int s = (dst - kFxBase) / X_Count, p = (dst - kFxBase) % X_Count - X_P0;
    static const int makeup = fxParamIndex(FxComp, "kParamMakeup");
    return p >= 0 && p == makeup && std::lround(G(fxP(s, X_Type))) == FxComp;
  }

  // K-485: whole-number pitch knobs (oscillator octave and semitones, sub octave) take the stepped imported law
  bool steppedKnob(int dst) const {
    if (dst == subP(S_Octave)) return true;
    if (dst < kOscBase || dst >= kOscBase + kOscs * O_Count) return false;
    const int p = (dst - kOscBase) % O_Count;
    return p == O_Octave || p == O_Semi;
  }

  void buildMatrix() {
    const bool law = modLaw_ = G(tailP(T_ModLaw)) >= 0.5f;
    std::fill(destOf_.begin(), destOf_.end(), -1);
    slotCount_ = 0;
    destCount_ = 0;
    audioSrc_ = false;
    lfoUsed_ = 0;
    envUsed_ = 0;
    retrigUsed_ = 0;
    const bool vitalOn = aux_ && aux_->model.vital.active;
    for (int s = 0; s < kModSlots; ++s) {
      const int src = static_cast<int>(std::lround(G(modP(s, M_Source))));
      const int dst = static_cast<int>(std::lround(G(modP(s, M_Dest)))) - 1;
      const int vSrc = vitalOn ? aux_->model.vital.mod[static_cast<size_t>(s)].vitalSrc : 0;
      const int vDst = vitalOn ? aux_->model.vital.mod[static_cast<size_t>(s)].vitalDest : 0;
      if (G(modP(s, M_Bypass)) >= 0.5f) continue;
      if (vSrc == 0 && (src <= SrcNone || src >= SourceCount)) continue;
      if (vDst == 0 && (dst < 0 || dst >= kParamCount || !modulatable(dst))) continue;
      if (vDst == 0 && dst >= kRetrigBase && dst < kRetrigBase + kRetrigs) retrigUsed_ |= 1u << (dst - kRetrigBase);
      int d = -1;
      if (vDst == 0) {
        d = destOf_[static_cast<size_t>(dst)];
        if (d < 0) {
          d = destCount_++;
          destOf_[static_cast<size_t>(dst)] = d;
          destParam_[d] = dst;
          cubeDest_[static_cast<size_t>(d)] = static_cast<uint8_t>(!law ? 0 : cubeKnob(dst) ? 1 : squareKnob(dst) ? 2 : (dst == G_EnvScale || dst == G_LfoScale) ? 3 : steppedKnob(dst) ? 4 : 0);
        }
      }
      for (int q : {src, static_cast<int>(std::lround(G(modP(s, M_Aux))))}) {
        if (q >= SrcLfo1 && q <= SrcLfo10) lfoUsed_ |= 1u << (q - SrcLfo1);
        if (q >= SrcLfo1Y && q <= SrcLfo10Y) lfoUsed_ |= 1u << (q - SrcLfo1Y);
        if (q >= SrcEnv1 && q <= SrcEnv4) envUsed_ |= 1u << (q - SrcEnv1);
      }
      Slot& sl = slots_[slotCount_++];
      sl.index = s;
      sl.src = src;
      sl.aux = static_cast<int>(std::lround(G(modP(s, M_Aux))));
      sl.dest = d;
      if ((src >= SrcNoise && src <= SrcSub) || src == SrcFilter1 || src == SrcFilter2) audioSrc_ = true;
    }
    if (!law) return;
    // Imported matrix law: a macro passes its modulated value on, whatever the slot order (J-203i:
    // a route into a macro in a later slot reached the routes that read the macro only on the next
    // pass, i.e. never, since offsets restart each pass). Routes into macros run first, each
    // after the routes that move its own source macro (chain depth; cycles stop at 8).
    auto macroOf = [](int k) { return k >= macroP(0) && k < macroP(0) + kMacros ? k - macroP(0) : -1; };
    int depth[kMacros] = {};
    for (int pass = 0; pass < kMacros; ++pass)
      for (int i = 0; i < slotCount_; ++i) {
        if (slots_[i].dest < 0) continue;
        const int m = macroOf(destParam_[slots_[i].dest]), k = slots_[i].src >= SrcMacro1 && slots_[i].src <= SrcMacro8 ? slots_[i].src - SrcMacro1 : -1;
        if (m >= 0 && k >= 0 && k != m) depth[m] = std::min(kMacros, std::max(depth[m], depth[k] + 1));
      }
    auto key = [&](const Slot& s) {
      if (s.dest < 0 || macroOf(destParam_[s.dest]) < 0) return 100;
      return s.src >= SrcMacro1 && s.src <= SrcMacro8 ? depth[s.src - SrcMacro1] : 0;
    };
    std::stable_sort(slots_, slots_ + slotCount_, [&](const Slot& a, const Slot& b) { return key(a) < key(b); });
  }

  // ---------------------------------------------------------------- notes
  int activeCount() const {
    int c = 0;
    for (const auto& n : notes_)
      if (n.active && !n.stealing) ++c;
    return c;
  }
  double notePitch(double pitch) const {
    if (!aux_ || !aux_->hasTuning) return pitch;
    const int k = std::clamp(static_cast<int>(std::floor(pitch)), 0, 126);
    const double f = pitch - k;
    return aux_->tuning[static_cast<size_t>(k)] + (aux_->tuning[static_cast<size_t>(k + 1)] - aux_->tuning[static_cast<size_t>(k)]) * f;
  }
  void startGlide(Note& n, double target, double secs) {
    n.glideFrom = n.pitch;
    n.glideTarget = target;
    n.glideLinear = false;
    n.glideTotal = n.glideLeft = std::max(0.0, secs);
    if (secs <= 0) n.pitch = target;
  }
  double portaSecs(double from, double to) const {
    double t = portaTime(GV(G_PortaTime));
    if (G(G_PortaScaled) >= 0.5f) t *= std::fabs(to - from) / 12.0;
    return t;
  }

  // note input: through the clip player and the arpeggiator when they are on
  void noteIn(uint32_t id, double pitch, float vel, const NoteProps& props, bool external) {
    const int key = std::clamp(static_cast<int>(std::lround(pitch)), 0, 127);
    if (external && recording_.load(std::memory_order_relaxed)) {
      // recording a clip: the note sounds directly and is reported to the editor
      for (auto& h : recIds_)
        if (h.first == 0) {
          h = {id, key};
          break;
        }
      recPush(key, vel, true);
      playNote(id, pitch, vel, props);
      return;
    }
    if (external) {
      const bool seq = (G(G_ClipOn) >= 0.5f && aux_) || G(G_ArpOn) >= 0.5f;
      // trigger octave: its twelve keys pick the clip / arp slot instead of playing
      const int trig = static_cast<int>(G(G_TrigOctave));
      if (seq && trig >= 1 && key >= (trig - 1) * 12 && key < trig * 12) {
        arpSel_ = clipSel_ = key - (trig - 1) * 12;
        for (auto& h : idKeys_)
          if (h.first == 0) {
            h = {id, 1000};  // a trigger key: its note-off is swallowed
            break;
          }
        return;
      }
      if (seq) {  // remember the key of this note id (note-offs arrive by id)
        for (auto& h : idKeys_)
          if (h.first == 0) {
            h = {id, key};
            break;
          }
      }
      if (G(G_ClipOn) >= 0.5f && aux_ && (aux_->model.clipRun == 0 || aux_->model.clipSpan >= 0)) {
        const ClipSlot& cs = aux_->model.clip[static_cast<size_t>(spanClipIdx())];
        if (cs.srcSpan && cs.span == 2) {  // poly span: one copy of the clip per held key
          ClipPlayer* p = nullptr;
          for (auto& sp : spanClip_)
            if (!sp.active() && sp.held() <= 0) p = &sp;
          if (!p) p = &spanClip_[static_cast<size_t>(spanNext_++ % spanClip_.size())];
          p->noteOn(key, vel, true);
          return;
        }
        clip_.noteOn(key, vel, cs.srcSpan && cs.span != 0 && cs.retrig);
        return;
      }  // with launched clips (clipRun) and no keyboard-span clip, the keys play the sound while the clips follow the song
      if (G(G_ArpOn) >= 0.5f && inArpZone(key)) {
        arp_.noteOn(key, vel);
        if (!aux_ || !aux_->model.arp[static_cast<size_t>(activeArp())].thru) return;
      }
      if (G(G_NoteLatch) >= 0.5f && heldExternal_ == 0)
        for (auto& n : notes_)
          if (n.active && !n.stealing) release(n);
      ++heldExternal_;
    }
    playNote(id, pitch, vel, props);
  }
  void noteOutId(uint32_t id) {
    bool found = false;
    for (auto& n : notes_)
      if (n.active && n.id == id) found = true;
    for (auto& h : recIds_)
      if (h.first == id && id != 0) {
        recPush(h.second, 0, false);
        h.first = 0;
        if (found) stopNote(id);
        return;
      }
    // external notes into the clip player / arp are keyed by pitch
    if (G(G_ClipOn) >= 0.5f || G(G_ArpOn) >= 0.5f) {
      for (auto& h : idKeys_)
        if (h.first == id && h.second >= 1000) {
          h.first = 0;
          return;
        }
      for (auto& h : idKeys_)
        if (h.first == id) {
          if (G(G_ClipOn) >= 0.5f) {
            clip_.noteOff(h.second);
            for (auto& sp : spanClip_)
              if (sp.held() > 0 && sp.key() == h.second) {
                sp.noteOff(h.second);
                break;
              }
          }
          if (G(G_ArpOn) >= 0.5f && inArpZone(h.second)) arp_.noteOff(h.second);
          h.first = 0;
        }
    }
    if (heldExternal_ > 0) --heldExternal_;
    if (G(G_NoteLatch) >= 0.5f) return;
    if (!found) {
      // J-203a: in mono a held key whose voice was taken over by a later key is still remembered
      // for the return; its release must forget it, or the last release glides back to it instead of
      // ending the note (a mono chord then never releases and later notes join a silent legato voice)
      for (size_t i = 0; i < held_.size(); ++i)
        if (held_[i].id == id) {
          held_.erase(held_.begin() + static_cast<std::ptrdiff_t>(i));
          break;
        }
      return;
    }
    stopNote(id);
  }
  void stopNote(uint32_t id) {
    // mono: return to the previous held key
    for (size_t i = 0; i < held_.size(); ++i)
      if (held_[i].id == id) {
        held_.erase(held_.begin() + static_cast<std::ptrdiff_t>(i));
        break;
      }
    if (mono()) {
      Note* n = monoNote();
      if (n && n->id == id) {
        if (!held_.empty()) {
          const HeldKey& h = held_.back();
          n->id = h.id;
          n->key = h.key;
          startGlide(*n, h.pitch, portaSecs(n->pitch, h.pitch));
          return;
        }
        if (!sustain_) release(*n);
        return;
      }
    }
    for (auto& n : notes_)
      if (n.active && n.id == id && !sustain_) release(n);
  }
  bool mono() const { return G(G_Mono) >= 0.5f; }
  Note* monoNote() {
    for (auto& n : notes_)
      if (n.active && !n.stealing) return &n;
    return nullptr;
  }
  void release(Note& n) {
    if (!n.held) return;
    n.held = false;
    for (int e = 0; e < kEnvs; ++e) {
      EnvSet p = envSet(&n, e);
      if (n.env[e].stage != 0) envStage(n.env[e], 5, p, srv_);
    }
    if (aux_ && aux_->model.vital.active) {
      for (int e = 0; e < 2; ++e) {
        EnvSet p = vitalEnvSet(e);
        if (n.vitalEnv[e].stage != 0) envStage(n.vitalEnv[e], 5, p, srv_);
      }
    }
    for (auto& o : n.osc) o.release();
  }
  void steal(Note& n) {
    n.stealing = true;
    n.fade = 1;
    n.fadeStep = static_cast<float>(1.0 / std::max(1.0, 0.003 * srv_));
  }
  Note* allocate(int key, float vel) {
    const int poly = std::clamp(static_cast<int>(std::lround(G(G_Poly))), 1, kMaxVoices);
    if (G(G_SameNote) >= 0.5f)
      for (auto& n : notes_)
        if (n.active && !n.stealing && n.key == key) {
          steal(n);
          if (modLaw_) n.fadeStep = static_cast<float>(1.0 / std::max(1.0, 0.02 * srv_));  // imported: a 20 ms release
        }
    int count = activeCount();
    while (count >= poly) {
      Note* victim = nullptr;
      const int prio = static_cast<int>(G(G_Priority));
      for (auto& n : notes_) {
        if (!n.active || n.stealing) continue;
        if (!victim) {
          victim = &n;
          continue;
        }
        bool better = false;
        if (!n.held && victim->held) better = true;  // released voices go first
        else if (n.held == victim->held) {
          switch (prio) {
            case 1: better = n.age > victim->age; break;                 // oldest kept: steal the newest
            case 2: better = n.key < victim->key; break;                 // highest kept
            case 3: better = n.key > victim->key; break;                 // lowest kept
            case 4: better = n.vel < victim->vel; break;                 // loudest kept
            default: better = n.age < victim->age; break;                // newest kept
          }
        }
        if (better) victim = &n;
      }
      if (!victim) break;
      if (G(G_Priority) >= 0.5f && G(G_Priority) < 1.5f && victim->held) return nullptr;  // "oldest": the new note is dropped
      steal(*victim);
      takeover_ = victim;
      --count;
    }
    (void)vel;
    for (auto& n : notes_)
      if (!n.active) return &n;
    // all slots busy: reuse the quietest fading one
    Note* q = &notes_[0];
    for (auto& n : notes_)
      if (n.stealing && n.fade < q->fade) q = &n;
    return q;
  }

  EnvSet envSet(const Note* n, int e) const {
    EnvSet p;
    const double scale = V(n, G_EnvScale) * (n ? (1.0 + n->rndEnv + n->vc.env * 0.5) : 1.0);
    const double beat = 60.0 / tempo_;
    const bool bpm = V(n, envP(e, E_Bpm)) >= 0.5f;
    const bool envLaw = G(tailP(T_EnvLaw)) >= 0.5f;
    auto tm = [&](int k) { return graph::envStageSeconds(V(n, envP(e, k)), bpm, envLaw, beat, scale); };  // K-538: shared with the graph
    p.a = tm(E_Attack), p.h = tm(E_Hold), p.d = tm(E_Decay), p.r = tm(E_Release);
    p.s = levelGain(V(n, envP(e, E_Sustain)));
    p.ca = V(n, envP(e, E_CurveA)), p.cd = V(n, envP(e, E_CurveD)), p.cr = V(n, envP(e, E_CurveR));
    p.start = V(n, envP(e, E_Start)), p.end = V(n, envP(e, E_End));
    p.steep = G(tailP(T_EnvLaw)) >= 0.5f;
    if (aux_ && aux_->model.vital.active && e < 4) {
      const auto& ve = aux_->model.vital.env[static_cast<size_t>(e)];
      p.vital = true;
      p.delay = std::max(0.0, static_cast<double>(ve.delay) * scale);
      p.pa = ve.atkPower;
      p.pd = ve.decPower;
      p.pr = ve.relPower;
    }
    return p;
  }
  EnvSet vitalEnvSet(int idx) const {
    EnvSet p;
    if (!aux_ || !aux_->model.vital.active || idx < 0 || idx > 1) return p;
    const auto& ve = aux_->model.vital.env[static_cast<size_t>(4 + idx)];
    p.vital = true;
    p.delay = std::max(0.0, static_cast<double>(ve.delay));
    p.a = std::max(0.0, static_cast<double>(ve.attack));
    p.h = std::max(0.0, static_cast<double>(ve.hold));
    p.d = std::max(0.0, static_cast<double>(ve.decay));
    p.s = std::clamp(static_cast<double>(ve.sustain), 0.0, 1.0);
    p.r = std::max(0.0, static_cast<double>(ve.release));
    p.pa = ve.atkPower;
    p.pd = ve.decPower;
    p.pr = ve.relPower;
    p.start = 0.0;
    p.end = 0.0;
    return p;
  }

  static float evalExprCurve(const std::vector<std::pair<float, float>>& pts, double t, float defVal) {
    if (pts.empty()) return defVal;
    if (t <= pts.front().first) return pts.front().second;
    for (size_t i = 1; i < pts.size(); ++i) {
      if (t <= pts[i].first) {
        const double w = static_cast<double>(pts[i].first) - static_cast<double>(pts[i - 1].first);
        const double f = w > 1e-9 ? std::clamp((t - pts[i - 1].first) / w, 0.0, 1.0) : 1.0;
        return static_cast<float>(pts[i - 1].second + (pts[i].second - pts[i - 1].second) * f);
      }
    }
    return pts.back().second;
  }
  void evalClipExpr(Note& n) const {
    n.exprGain = 1.f;
    n.exprPitch = 0.0;
    if (!aux_ || n.clipSlot < 0 || n.clipSlot >= kClipSlots || n.clipNote < 0) return;
    const auto& ns = aux_->model.clip[static_cast<size_t>(n.clipSlot)].notes;
    if (static_cast<size_t>(n.clipNote) >= ns.size()) return;
    const ClipNote& cn = ns[static_cast<size_t>(n.clipNote)];
    if (!cn.exprGain.empty()) n.exprGain = 4.f * std::clamp(evalExprCurve(cn.exprGain, n.clipAge, 0.25f), 0.f, 1.f);
    if (!cn.exprPitch.empty()) n.exprPitch = 96.0 * (static_cast<double>(evalExprCurve(cn.exprPitch, n.clipAge, 0.5f)) - 0.5);
  }

  void playNote(uint32_t id, double pitch, float vel, const NoteProps& props, int clipSlot = -1, int clipNote = -1) {
    fxRetrig_ = true;
    const int key = std::clamp(static_cast<int>(std::lround(pitch)), 0, 127);
    const double target = notePitch(pitch) + G(G_Transpose);
    takeover_ = nullptr;
    if (mono()) {
      HeldKey h{id, key, target};
      held_.push_back(h);
      if (held_.size() > 64) held_.erase(held_.begin());
      Note* n = monoNote();
      const bool legato = G(G_Legato) >= 0.5f && n && n->held;
      if (n && (legato || G(G_PortaAlways) >= 0.5f || n->held)) {
        // legato / glide: keep the note, move its pitch (and mark held so a note retriggered during
        // release on a Mono + PortaAlways preset releases cleanly when its key goes up!)
        const double from = n->pitch;
        n->held = true;
        n->id = id;
        n->key = key;
        n->vel = vel;
        n->clipSlot = clipSlot;
        n->clipNote = clipNote;
        n->clipAge = 0.0;
        evalClipExpr(*n);
        startGlide(*n, target, legato || G(G_PortaAlways) >= 0.5f ? portaSecs(from, target) : 0.0);
        if (!legato) {
          retrigger(*n, false);
        } else {
          legatoRetrig(*n);
        }
        lastPitch_ = target;
        return;
      }
      if (n) steal(*n), takeover_ = n;
    }
    Note* n = allocate(key, vel);
    if (!n) return;
    // Imported voice law: a stolen voice is taken over in place, without a fade; its envelopes
    // start their attack from the level they had (fitted and verified against the reference's output on a mono preset retriggered in its release)
    Note* prev = modLaw_ && takeover_ && takeover_ != n ? takeover_ : nullptr;
    const double from = lastPitch_;
    n->active = true;
    n->hasCtl = false;
    n->held = true;
    n->stealing = false;
    n->fade = 1;
    n->id = id;
    n->key = key;
    n->chan = props.color;
    n->vel = vel;
    n->relVel = props.release;
    n->props = props;
    n->clipSlot = clipSlot;
    n->clipNote = clipNote;
    n->clipAge = 0.0;
    evalClipExpr(*n);
    n->age = ++ageCounter_;
    n->pitch = target;
    n->glideLeft = 0;
    const double pt = portaTime(G(G_PortaTime));
    if (pt > 0 && (G(G_PortaAlways) >= 0.5f || activeCount() > 1) && lastPitch_ >= 0) startGlide(*n, target, portaSecs(from, target)), n->pitch = from;
    lastPitch_ = target;
    // per-note randoms and voice control
    n->rnd1 = rngUni(rng_);
    n->rnd2 = rngUni(rng_);
    n->rndDisc = std::floor(rngUni(rng_) * 8.f) / 7.f;
    alt_ = !alt_;
    n->alt1 = alt_ ? 1.f : 0.f;
    alt2_ = (alt2_ + 1) & 3;
    n->alt2 = alt2_ >= 2 ? 1.f : 0.f;
    const int steps = std::clamp(static_cast<int>(std::lround(G(G_VcSteps))), 1, 8);
    vcStep_ = (vcStep_ + 1) % steps;
    n->vc = aux_ ? aux_->model.voiceSeq[static_cast<size_t>(vcStep_)] : VoiceStep{};
    n->rndPan = rngBi(rng_) * G(G_RndPan);
    n->rndDet = rngBi(rng_) * G(G_RndDetune);
    n->rndCut = rngBi(rng_) * G(G_RndCutoff);
    n->rndEnv = rngBi(rng_) * G(G_RndEnv) * 0.5f;
    for (auto& o : n->uniRand)
      for (float& v : o) v = rngBi(rng_);
    int idx = 0;
    for (auto& x : notes_)
      if (&x == n) break;
      else ++idx;
    n->index = idx;
    n->polyAT = 0;
    for (float& v : n->slew) v = 0;
    for (float& v : n->off) v = 0;
    for (float& v : n->offR) v = 0;
    for (float& v : n->vOff) v = 0;
    for (float& v : n->last) v = 0;
    for (int r = 0; r < 4; ++r) {
      auto& vr = n->vrand[r];
      vr = VitalRandState{};
      vr.rng = 0x7f4a7c15u ^ static_cast<uint32_t>(n->age * 2654435761u + static_cast<uint32_t>(r) * 97u);
      vr.prev = vr.val = rngUni(vr.rng);
      vr.next = rngUni(vr.rng);
      vr.prevR = vr.valR = rngUni(vr.rng);
      vr.nextR = rngUni(vr.rng);
      vr.lx = 0.1 + rngUni(vr.rng) * 0.1;
    }
    for (auto& s : n->scan) s = 0;
    n->ampPrev = 0;
    // K-398 r21 (measured): an imported voice is at its gain from the first sample (an attack-0 click reaches full
    // level within 3 samples on the reference); the native voice glides in over ~100 samples
    n->ampSnap = modLaw_;
    n->f1->reset();
    n->f2->reset();
    // the note starts with its modulation in place: the matrix runs once on the note's own
    // sources (LFOs at their start) before the envelopes and oscillators take their settings
    // (measured on the reference: a macro on the amp attack time sets the first attack)
    for (int l = 0; l < kLfos; ++l)
      if (G(lfoP(l, L_Mono)) < 0.5f) startLfo(*n, l), stepLfo(n, n->lfo[l], l, 0.0, true, false);
    for (auto& e : n->env)
      if (e.stage == 0) e.level = 0;
    if (prev) {
      for (int e = 0; e < kEnvs; ++e) {
        n->env[e].level = prev->env[e].level;
        n->env[e].stage = prev->env[e].stage != 0 ? 5 : 0;
      }
      n->ampPrev = prev->ampPrev;
      n->ampSnap = false;
      prev->active = false;
      prev->stealing = false;
    }
    evalMatrix(n, n->off, 0.f);
    n->retrigHi = 0;
    if (retrigUsed_ != 0) {
      for (int r = 0; r < kRetrigs; ++r)
        if ((retrigUsed_ & (1u << r)) && V(n, retrigP(r)) >= 0.995f) n->retrigHi |= 1u << r;
    }
    retrigger(*n, true);
  }

  void legatoRetrig(Note& n) {
    // legato note: modules retrigger by their probability (and inverted envelopes)
    auto chance = [&](int r) { const float p = G(retrigP(r)); return p > 0 && (p >= 1 || rngUni(rng_) < p); };
    if (chance(0)) {
      retrigger(n, false);
      return;
    }
    for (int e = 0; e < kEnvs; ++e) {
      const bool inv = V(&n, envP(e, E_LegatoInv)) >= 0.5f;
      if (inv || (e > 0 && chance(5 + e))) startEnv(n, e);
    }
    for (int l = 0; l < kLfos; ++l)
      if (chance(9 + l)) startLfo(n, l);
    for (int o = 0; o < kOscs; ++o)
      if (chance(1 + o)) startOsc(n, o);
    if (chance(4)) n.sub.ph = V(&n, subP(S_Phase));
    if (chance(5)) startNoise(n);
  }

  void startEnv(Note& n, int e) {
    EnvSet p = envSet(&n, e);
    EnvState& s = n.env[e];
    const bool fromZero = V(&n, envP(e, E_Steal)) >= 0.5f;
    if (fromZero || s.stage == 0) s.level = p.start;
    envStage(s, p.delay > 1e-5 ? 6 : 1, p, srv_);
    n.envLag[e] = 0;
  }
  // Start phase: PHASE, snapped to the horizontal grid when "snap to grid" is on.
  double lfoStartPhase(const Note* n, int l) const {
    double ph = V(n, lfoP(l, L_Phase));
    if (V(n, lfoP(l, L_PhaseSnap)) >= 0.5f) {
      const double g = std::max(1.0, std::round(static_cast<double>(V(n, lfoP(l, L_GridX)))));
      ph = std::round(ph * g) / g;
    }
    return ph - std::floor(ph);
  }
  void startLfo(Note& n, int l) {
    LfoState& s = n.lfo[l];
    const int mode = static_cast<int>(V(&n, lfoP(l, L_Mode)));
    if (mode == LfoFree) {
      s.phase = globalLfo_[l].phase;
      s.envStart = s.phase;
      s.sm = globalLfo_[l].sm;
      s.smY = globalLfo_[l].smY;
      s.smInit = globalLfo_[l].smInit;
    } else {
      s.phase = lfoStartPhase(&n, l);
      s.envStart = s.phase;
      s.sm = s.smY = 0;
      s.smInit = false;
    }
    s.t = 0;
    n.lfoLag[l] = mode == LfoFree ? globalLag_[l] : 0;  // a free LFO copies a waiting clock: it waits as long
    s.done = false;
    if (G(tailP(T_LfoLaw)) >= 0.5f) {
      uint32_t sd = static_cast<uint32_t>(n.age) * 2654435761u + static_cast<uint32_t>(l + 1) * 2246822519u + 0x1234567u;
      sd ^= sd >> 16;
      sd *= 0x85ebca6bu;
      sd ^= sd >> 13;
      sd *= 0xc2b2ae35u;
      sd ^= sd >> 16;
      s.rng = sd ? sd : 1u;
      s.cycles = mode == LfoFree ? globalLfo_[l].cycles : 0;
      s.sh = mode == LfoFree ? globalLfo_[l].sh : rngUni(s.rng);
      s.shInit = true;
    } else {
      s.cycles = 0;
      s.rng = 0x9e3779b9u ^ static_cast<uint32_t>(n.age * 2654435761u + static_cast<uint32_t>(l));
      s.sh = rngUni(s.rng);
      s.shInit = false;
    }
    s.lx = 0.1 + rngUni(s.rng) * 0.1, s.ly = 0, s.lz = 0;
  }
  void startOsc(Note& n, int o) {
    OscSet s;
    oscSettings(n, o, s);
    const int mode = static_cast<int>(V(&n, oscP(o, O_PhaseMemory)));
    const bool law = G(tailP(T_OscLaw)) >= 0.5f;
    const float initPh = V(&n, oscP(o, O_Phase));
    n.livePh[o] = initPh;
    const float randPh = V(&n, oscP(o, O_RandPhase));
    // K-398: imported multisample oscillators apply the global velocity curve (scalars.velo)
    // to both SFZ velocity-layer selection and amp_veltrack gain scaling.
    float oscVel = n.vel;
    if (s.type == OscMultisample && s.msLaw && modLaw_ && aux_ && aux_->model.velo.size() >= 2)
      oscVel = static_cast<float>(curveAtLaw(aux_->model.velo, std::clamp(static_cast<double>(n.vel), 0.0, 1.0), true));
    if (law) {
      // Imported law (K-398): kContiguous (1) starts in-phase at InitialPhase on the first note and
      // continues from the previous voice's saved phases thereafter; kAll (2) decorrelates unison
      // voices per note without locking simultaneous chord notes onto one shared phaseMem_;
      // kPerVoice (0) shares one phase across unison.
      if (mode == 1 && !memSeeded_[o]) {
        const double p0 = static_cast<double>(initPh) - std::floor(static_cast<double>(initPh));
        for (int u = 0; u < kMaxUnison; ++u) phaseMem_[o][u] = p0;
        memSeeded_[o] = true;
      }
      // K-398: decorrelate PRNG seeds across granular clouds and 3-oscillator stacks
      // so consecutive xorshift32 states do not correlate grain clouds or Osc B -> Osc C PD/FM/RM.
      uint32_t oscSeed = rngNext(rng_);
      if (s.type == OscGranular) {
        oscSeed ^= 0x9e3779b9u * static_cast<uint32_t>(o + 1);
      } else if (o >= 2) {
        oscSeed ^= 0x9e3779b9u * static_cast<uint32_t>(o);
        oscSeed ^= oscSeed >> 16;
        oscSeed *= 0x85ebca6bu;
        oscSeed ^= oscSeed >> 13;
        oscSeed *= 0xc2b2ae35u;
        oscSeed ^= oscSeed >> 16;
      }
      if (mode == 2 && !memSeeded_[o]) {
        // First note after reset keeps u==0 at InitialPhase (J-203i / J-203m: init saw + sine sub sum in phase)
        // while unison u>0 decorrelates by RandPhase; subsequent / chord notes get full per-note randomization.
        memSeeded_[o] = true;
        n.osc[o].start(s, initPh, randPh, V(&n, oscP(o, O_UniRandStart)), -2, nullptr, oscSeed, n.key, oscVel);
      } else {
        n.osc[o].start(s, initPh, randPh, V(&n, oscP(o, O_UniRandStart)), mode,
                       mode == 1 ? phaseMem_[o] : nullptr, oscSeed, n.key, oscVel);
      }
    } else {
      memSeeded_[o] = true;
      n.osc[o].start(s, initPh, randPh, V(&n, oscP(o, O_UniRandStart)), mode,
                     mode > 0 ? phaseMem_[o] : nullptr, rngNext(rng_), n.key, oscVel);
    }
    n.scan[o] = 0;
    n.menv[o] = 0;
    n.menvStage[o] = 1;
    n.menvT[o] = 0;
  }
  void startNoise(Note& n) {
    const int t = static_cast<int>(V(&n, noiseP(N_Type)));
    const auto& fn = factoryNoises();
    const NoiseSrc* src = t >= 1 && t - 1 < static_cast<int>(fn.size()) ? &fn[static_cast<size_t>(t - 1)] : nullptr;
    n.noise.start(src, t == 0 && aux_ ? aux_->noiseFile.get() : nullptr, V(&n, noiseP(N_Phase)), V(&n, noiseP(N_RandPhase)), rngNext(rng_));
  }
  void retrigger(Note& n, bool fresh) {
    for (int e = 0; e < kEnvs; ++e) startEnv(n, e);
    if (aux_ && aux_->model.vital.active) {
      for (int e = 0; e < 2; ++e) {
        EnvSet p = vitalEnvSet(e);
        n.vitalEnv[e].level = 0;
        envStage(n.vitalEnv[e], p.delay > 1e-5 ? 6 : 1, p, srv_);
      }
    }
    for (int l = 0; l < kLfos; ++l) {
      const int mode = static_cast<int>(V(&n, lfoP(l, L_Mode)));
      if (fresh || mode != LfoFree) startLfo(n, l);
    }
    for (int o = 0; o < kOscs; ++o) startOsc(n, o);
    if (fresh && V(&n, subP(S_ContPhase)) < 0.5f) n.sub.ph = V(&n, subP(S_Phase));
    else if (fresh) n.sub.ph = subPhase_;
    startNoise(n);
  }

  // ---------------------------------------------------------------- modulation
  struct Slot {
    int index = 0, src = 0, aux = 0, dest = 0;
  };
  float sourceValue(const Note* n, int s) const {
    switch (s) {
      case SrcNone: return 0;
      case SrcVelo:
        if (n && modLaw_ && aux_->model.velo.size() >= 2) return static_cast<float>(curveAtLaw(aux_->model.velo, std::clamp(static_cast<double>(n->vel), 0.0, 1.0), true));
        return n ? curve129(aux_->velo, n->vel) : 0;
      case SrcNote:
        if (n && modLaw_ && aux_->model.note.size() >= 2) return static_cast<float>(curveAtLaw(aux_->model.note, std::clamp(n->pitch, 0.0, 127.0) / 127.0, true));
        return n ? curve129(aux_->note, static_cast<float>(std::clamp(n->pitch, 0.0, 127.0) / 127.0)) : 0;
      case SrcActiveVoices: return std::min(1.f, static_cast<float>(activeCount()) / std::max(1.f, G(G_Poly)));
      case SrcAlt1: return n ? n->alt1 : 0;
      case SrcAlt2: return n ? n->alt2 : 0;
      case SrcRandDiscrete: return n ? n->rndDisc : 0;
      case SrcRand1: return n ? n->rnd1 : 0;
      case SrcRand2: return n ? n->rnd2 : 0;
      case SrcReleaseVelo: return n ? n->relVel : 0;
      case SrcVoiceIndex: return n ? static_cast<float>(n->index) / std::max(1.f, G(G_Poly) - 1) : 0;
      case SrcVoiceMod1: return n ? n->vc.mod1 * 0.5f + 0.5f : 0.5f;
      case SrcVoiceMod2: return n ? n->vc.mod2 * 0.5f + 0.5f : 0.5f;
      case SrcNoise: return n ? n->last[3] : 0;
      case SrcOscA: return n ? n->last[0] : 0;
      case SrcOscB: return n ? n->last[1] : 0;
      case SrcOscC: return n ? n->last[2] : 0;
      case SrcSub: return n ? n->last[4] : 0;
      case SrcExprX:
        if (!n) return 0.5f;
        return mpe() ? chanBend_[n->chan & 15] * 0.5f + 0.5f : n->props.pan * 0.5f + 0.5f;
      case SrcExprY:
        if (!n) return 0;
        {
          const float y = mpe() ? chanY_[n->chan & 15] : n->props.modX;
          return G(G_MpeYBipolar) >= 0.5f ? y * 2.f - 1.f : y;  // bipolar: centred on the middle position
        }
      case SrcExprZ:
        if (!n) return 0;
        return mpe() ? chanZ_[n->chan & 15] : n->props.modY;
      case SrcFilter1: return n ? n->last[5] : 0;
      case SrcFilter2: return n ? n->last[6] : 0;
      case SrcModWheel: return hasModWheel_ ? modWheel_ : G(G_ModWheel);
      case SrcAftertouch: return pressure_;
      case SrcPolyAT: return n ? n->polyAT : 0;
      case SrcPitchBend: return std::clamp(G(G_PitchWheel) + wheel_, -1.f, 1.f);
      case SrcFixed: return 1;
      default: break;
    }
    if (s >= SrcEnv1 && s <= SrcEnv4) return n ? static_cast<float>(n->env[s - SrcEnv1].level) : 0;
    if (s >= SrcLfo1 && s <= SrcLfo10) {
      const int l = s - SrcLfo1;
      if (G(lfoP(l, L_Mono)) >= 0.5f) return static_cast<float>(globalLfo_[l].out);
      if (!n) {
        if (modLaw_ && static_cast<int>(G(lfoP(l, L_Mode))) == LfoEnvelope) return lastPolyLfo_[l];
        return static_cast<float>(globalLfo_[l].out);
      }
      return static_cast<float>(n->lfo[l].out);
    }
    if (s >= SrcLfo1Y && s <= SrcLfo10Y) {
      const int l = s - SrcLfo1Y;
      if (G(lfoP(l, L_Mono)) >= 0.5f) return static_cast<float>(globalLfo_[l].y);
      if (!n) {
        if (modLaw_ && static_cast<int>(G(lfoP(l, L_Mode))) == LfoEnvelope) return lastPolyLfoY_[l];
        return static_cast<float>(globalLfo_[l].y);
      }
      return static_cast<float>(n->lfo[l].y);
    }
    // Imported matrix law: a macro that is itself a destination passes its modulated value on
    // (measured: macro 8 at 100 % -> macro 1 by 25 % -> a volume route of 50 % adds 0.125)
    if (s >= SrcMacro1 && s <= SrcMacro8) return modLaw_ ? std::clamp(V(n, macroP(s - SrcMacro1)), 0.f, 1.f) : G(macroP(s - SrcMacro1));
    return 0;
  }
  // Per-note properties that stay meaningful after the note ends (velocity, key, ...).
  static bool heldNoteSource(int s) {
    return s == SrcVelo || s == SrcNote || s == SrcReleaseVelo || s == SrcAlt1 || s == SrcAlt2 || s == SrcRandDiscrete || s == SrcRand1 ||
           s == SrcRand2 || s == SrcVoiceIndex;
  }
  static bool bipolarSource(int s) {
    return s == SrcPitchBend || (s >= SrcNoise && s <= SrcSub) || s == SrcFilter1 || s == SrcFilter2;
  }
  static float curve129(const std::array<float, 129>& c, float x) {
    const float u = std::clamp(x, 0.f, 1.f) * 128.f;
    const int i = std::min(127, static_cast<int>(u));
    return c[static_cast<size_t>(i)] + (c[static_cast<size_t>(i + 1)] - c[static_cast<size_t>(i)]) * (u - static_cast<float>(i));
  }
  float shapeMod(int slot, float v, bool auxCurve, bool bipolarInput = false) const {
    const auto& has = auxCurve ? aux_->hasAuxCurve : aux_->hasModCurve;
    if (has[static_cast<size_t>(slot)] && modLaw_) {  // Imported matrix law: drawn curves bend on the imported segment law
      const Curve& c = auxCurve ? aux_->model.auxCurve[static_cast<size_t>(slot)] : aux_->model.modCurve[static_cast<size_t>(slot)];
      // K-398: bipolar audio/bend sources span [-1, +1] across a drawn curve's [0, 1] x-axis (silence 0.0 -> x = 0.5).
      const double x = bipolarInput ? std::clamp(static_cast<double>(v) * 0.5 + 0.5, 0.0, 1.0)
                                    : std::clamp(static_cast<double>(v), 0.0, 1.0);
      return static_cast<float>(curveAtLaw(c, x, true));
    }
    if (has[static_cast<size_t>(slot)]) {
      const auto& c = auxCurve ? aux_->auxCurve[static_cast<size_t>(slot)] : aux_->modCurve[static_cast<size_t>(slot)];
      const float u = std::clamp(v, 0.f, 1.f) * 64.f;
      const int i = std::min(63, static_cast<int>(u));
      return c[static_cast<size_t>(i)] + (c[static_cast<size_t>(i + 1)] - c[static_cast<size_t>(i)]) * (u - static_cast<float>(i));
    }
    const float b = G(modP(slot, auxCurve ? M_AuxCurve : M_Curve));
    if (std::fabs(b) < 1e-4f) return v;
    const float sgn = v < 0 ? -1.f : 1.f;
    if (modLaw_) return sgn * static_cast<float>(sourceCurve(std::fabs(v), b));
    return sgn * static_cast<float>(bendCurve(std::fabs(v), b));
  }
  // Imported matrix law (J-203g, measured on the reference with a macro route to a level, curves
  // -100..100 at inputs 0.1..0.9): an exponential bend, y = (e^(a x) - 1) / (e^a - 1) with
  // a = 10 atanh(|c|) for c < 0 (c = -0.5: 0.013 at 0.25, 0.063 at 0.5, 0.255 at 0.75), mirrored
  // (y = 1 - f(1 - x)) for c > 0
  static double sourceCurve(double x, double c) {
    x = std::clamp(x, 0.0, 1.0);
    const double a = 10.0 * std::atanh(std::min(std::fabs(c), 0.9999));
    if (a < 1e-6) return x;
    const auto f = [a](double t) { return std::expm1(a * t) / std::expm1(a); };
    return c < 0 ? f(x) : 1.0 - f(1.0 - x);
  }
  // Evaluates the matrix for a note (or the global context when n is null).
  void evalMatrix(Note* n, float* off, float dtSec) {
    for (int d = 0; d < destCount_; ++d) off[d] = 0;
    if (n) {
      for (int d = 0; d < destCount_; ++d) n->offR[d] = 0;
      for (float& v : n->vOff) v = 0;
    }
    const bool vitalOn = aux_ && aux_->model.vital.active;
    for (int i = 0; i < slotCount_; ++i) {
      const Slot& s = slots_[i];
      const VitalModExt* vm = vitalOn ? &aux_->model.vital.mod[static_cast<size_t>(s.index)] : nullptr;
      float v = 0.f, vR = 0.f;
      bool isBi = bipolarSource(s.src);
      if (vm && vm->vitalSrc > 0) {
        if (vm->vitalSrc >= 1 && vm->vitalSrc <= 4) {
          v = n ? static_cast<float>(n->vrand[vm->vitalSrc - 1].val) : 0.5f;
          vR = n ? static_cast<float>(n->vrand[vm->vitalSrc - 1].valR) : 0.5f;
        } else if (vm->vitalSrc == 5 || vm->vitalSrc == 6) {
          v = vR = n ? static_cast<float>(n->vitalEnv[vm->vitalSrc - 5].level) : 0.f;
        } else if (vm->vitalSrc == 7) {  // stereo source: L = -1, R = +1
          v = -1.f;
          vR = 1.f;
          isBi = true;
        } else if (vm->vitalSrc == 8) {  // note_in_octave: 0..1
          v = vR = n ? static_cast<float>(n->key % 12) / 11.f : 0.f;
        }
      } else if (vitalOn && s.src >= SrcLfo1 && s.src < SrcLfo1 + 8) {
        const int l = s.src - SrcLfo1;
        const bool mono = G(lfoP(l, L_Mono)) >= 0.5f || !n;
        v = static_cast<float>(mono ? globalLfo_[l].out : n->lfo[l].out);
        vR = static_cast<float>(mono ? globalLfo_[l].outR : n->lfo[l].outR);
      } else {
        v = vR = sourceValue(n, s.src);
      }
      const bool bi = G(modP(s.index, M_Bipolar)) >= 0.5f;
      // Imported matrix law (K-398 r18, measured): a unipolar route reads pitch bend as 0.5 (bend + 1), so at rest it
      // moves its destination by half the amount (as the constant source at half the amount does); a filter's output
      // reads 0.5 (out + 1) while the filter is on and 0 while it is off (no audio-rate modulation from a silent filter);
      // so does an oscillator (r23)
      if (modLaw_ && !bi && !vm) {
        if (s.src == SrcPitchBend) {
          v = vR = 0.5f * (v + 1.f);
          isBi = false;
        } else if (s.src == SrcFilter1 || s.src == SrcFilter2) {
          const bool on = G(filtP(s.src == SrcFilter1 ? 0 : 1, F_Enable)) >= 0.5f;
          v = vR = on ? 0.5f * (v + 1.f) : 0.f;
          isBi = false;
        } else if (s.src >= SrcOscA && s.src <= SrcOscC && G(oscP(s.src - SrcOscA, O_Enable)) >= 0.5f) {
          // K-398 r23 (measured): an oscillator that is on reads 0.5 (out + 1) the same way (oscillator A on oscillator
          // B's fine tune at amount 100 / 50 moved it +68.6 / +50.5 cents where ours moved 2; null 0 -> -35 / -46 dB);
          // one that is off keeps reading a bipolar 0 (not measured)
          v = 0.5f * (v + 1.f);
          vR = 0.5f * (vR + 1.f);
          isBi = false;
        }
      }
      auto shapeVal = [&](float x) -> float {
        if (vm) {
          // Vital's connection law: the drawn map (if any) reads the source first; a bipolar
          // connection swings half its amount each way, (x - 0.5); the power bends the magnitude
          // as powerScale(|y|, -power) (with y = 2x - 1 and half the swing when bipolar).
          if (aux_->hasModCurve[static_cast<size_t>(s.index)]) x = shapeMod(s.index, x, false);
          const double p = -static_cast<double>(vm->power);
          if (isBi) {
            const double a = vitalPowerScale(std::min(1.0, std::fabs(static_cast<double>(x))), p);
            return static_cast<float>(x < 0 ? -a : a);
          }
          if (bi) {
            const double y = 2.0 * static_cast<double>(x) - 1.0;
            const double a = vitalPowerScale(std::min(1.0, std::fabs(y)), p);
            return static_cast<float>(0.5 * (y < 0 ? -a : a));
          }
          return static_cast<float>(vitalPowerScale(std::clamp(static_cast<double>(x), 0.0, 1.0), p));
        }
        x = isBi ? shapeMod(s.index, x, false, true) : shapeMod(s.index, x, false);
        // Imported matrix law: a bipolar route swings half its amount each way (measured: a macro
        // at 0 / 0.25 / 0.75 / 1 moves the destination by -0.5 / -0.25 / 0.25 / 0.5 of the amount;
        // an aux source scales the swing)
        if (!isBi && bi) x = modLaw_ ? x - 0.5f : x * 2.f - 1.f;
        return x;
      };
      v = shapeVal(v);
      vR = shapeVal(vR);
      if (s.aux > SrcNone && s.aux < SourceCount) {
        float a = shapeMod(s.index, std::clamp(sourceValue(n, s.aux), 0.f, 1.f), true);
        if (G(modP(s.index, M_AuxInv)) >= 0.5f) a = 1.f - a;
        v *= a;
        vR *= a;
      }
      const float amt = n ? V(n, modP(s.index, M_Amount)) : GV(modP(s.index, M_Amount));
      const float outv = n ? V(n, modP(s.index, M_Out)) : GV(modP(s.index, M_Out));
      float target = v * amt * outv;
      float targetR = vR * amt * outv;
      // smoothing (rise / fall)
      const float rise = G(modP(s.index, M_Rise)), fall = G(modP(s.index, M_Fall));
      float* sl = n ? &n->slew[s.index] : &gslew_[s.index];
      const float tc = target > *sl ? rise : fall;
      if (tc > 0) {
        const float c = 1.f - std::exp(-dtSec / (tc * tc * 2.f + 1e-4f));
        *sl += (target - *sl) * c;
        const float delta = *sl - target;
        target = *sl;
        targetR += delta;
      } else {
        *sl = target;
      }
      if (vm && vm->stereo) targetR = -target;
      if (vm && vm->vitalDest > 0 && vm->vitalDest < 16) {
        if (n) n->vOff[vm->vitalDest] += target * vm->vitalSpan;
      } else if (s.dest >= 0) {
        off[s.dest] += target;
        if (n) n->offR[s.dest] += targetR;
      }
      if (n) n->modOut[s.index] = target;
      else gmodOut_[s.index] = target;
    }
  }

  // ---------------------------------------------------------------- LFOs
  float lfoShapeAt(const Note* n, int l, double x) const {
    const LfoAux& la = aux_->lfo[static_cast<size_t>(l)];
    const std::vector<CurvePt>* pts = &la.pts;
    if (pts->empty()) {
      const int sh = gl::clampSafe(static_cast<int>(G(lfoP(l, L_Shape))), 1, static_cast<int>(aux_->factoryShapes.size()) - 1);
      pts = &aux_->factoryShapes[static_cast<size_t>(sh)];
    }
    const bool bank = G(tailP(T_LfoLaw)) >= 0.5f;
    if (aux_->busLinks.empty()) return static_cast<float>(curveAtLaw(*pts, x, bank));
    // point modulation: copy, move, evaluate. Each link offsets its point from the stored shape
    // (two links on one point and axis do not add up; the later one wins); X moves stay between
    // the neighbours as already moved, the first point's X moves twice as far, and the closing
    // point shares the first point's Y. Fitted and verified against the reference's output.
    CurvePt tmp[128];
    const int cnt = std::min(128, static_cast<int>(pts->size()));
    for (int i = 0; i < cnt; ++i) tmp[i] = (*pts)[static_cast<size_t>(i)];
    for (const auto& b : aux_->busLinks) {
      if (b.lfo != l || b.point >= cnt || b.axis > 2) continue;
      const float bus = V(n, busP(b.bus)) * b.depth;
      const CurvePt& base = (*pts)[static_cast<size_t>(b.point)];
      CurvePt& p = tmp[b.point];
      if (b.axis == 0) {
        const float lo = b.point > 0 ? tmp[b.point - 1].x : 0.f, hi = b.point + 1 < cnt ? tmp[b.point + 1].x : 1.f;
        p.x = gl::clampSafe((b.point + 1 == cnt ? 1.f : base.x) + bus * (b.point == 0 ? 1.f : 0.5f), lo, std::max(lo, hi));
      } else if (b.axis == 1) {
        const bool closing = b.point + 1 == cnt && cnt > 1;
        p.y = std::clamp((closing ? (*pts)[0].y : base.y) + bus * 0.5f, 0.f, 1.f);
        if (b.point == 0 && cnt > 1) tmp[cnt - 1].y = p.y;
      } else if (b.point + 1 < cnt) {  // a point's curve bends the segment that leaves it
        CurvePt& q = tmp[b.point + 1];
        q.c = std::clamp((*pts)[static_cast<size_t>(b.point + 1)].c + bus, -1.f, 1.f);
      }
    }
    if (x <= tmp[0].x) return tmp[0].y;
    for (int i = 1; i < cnt; ++i)
      if (x <= tmp[i].x) {
        const double w = tmp[i].x - tmp[i - 1].x;
        if (w <= 1e-9) return tmp[i].y;
        const double t = (x - tmp[i - 1].x) / w;
        return static_cast<float>(tmp[i - 1].y + (tmp[i].y - tmp[i - 1].y) * (bank ? bankBend(t, tmp[i].c) : bendCurve(t, tmp[i].c)));
      }
    return tmp[cnt - 1].y;
  }
  bool hasPathLinks(int l) const {
    for (const auto& b : aux_->busLinks)
      if (b.lfo == l && b.axis >= 3) return true;
    return false;
  }
  // Path LFO evaluation (optional point modulation via link axes 3 / 4 / 5: X, Y, or segment curve).
  // Imported law (K-398): equal time per segment across N vertices (closed loop N segments when
  // !pathOpen, open polyline N-1 segments when pathOpen), 2D perpendicular quadratic Bezier bulge
  // per segment, returning X on `y` (SrcLfo1..10) and Y on `y2` (SrcLfo1Y..10Y).
  void pathAt(const Note* n, int l, double x, double& y, double& y2, bool law) const {
    const LfoAux& la = aux_->lfo[static_cast<size_t>(l)];
    CurvePt tmp[128];
    float px[128];
    const int cnt = std::min(128, static_cast<int>(la.path.size()));
    for (int i = 0; i < cnt; ++i) {
      tmp[i] = la.path[static_cast<size_t>(i)];
      px[i] = static_cast<size_t>(i) < la.pathX.size() ? la.pathX[static_cast<size_t>(i)] : tmp[i].x;
    }
    for (const auto& b : aux_->busLinks) {
      if (b.lfo != l || b.axis < 3 || b.point >= cnt) continue;
      const float bus = V(n, busP(b.bus)) * b.depth * 0.5f;
      const size_t k = static_cast<size_t>(b.point);
      if (b.axis == 3) {
        px[k] = std::clamp((k < la.pathX.size() ? la.pathX[k] : la.path[k].x) + bus, 0.f, 1.f);
      } else if (b.axis == 4) {
        tmp[k].y = std::clamp(la.path[k].y + (law ? bus : -bus), 0.f, 1.f);
      } else if (law) {
        tmp[k].c = std::clamp(la.path[k].c + 2.f * bus, -1.f, 1.f);
      } else if (b.point + 1 < cnt) {
        tmp[k + 1].c = std::clamp(la.path[k + 1].c + 2.f * bus, -1.f, 1.f);
      }
    }
    if (law) {
      const int segs = la.pathOpen ? (cnt - 1) : cnt;
      if (segs <= 0) {
        y = px[0], y2 = tmp[0].y;
        return;
      }
      const double u = std::clamp(x, 0.0, 1.0) * static_cast<double>(segs);
      int i = static_cast<int>(std::floor(u));
      double t = u - static_cast<double>(i);
      if (i >= segs) {
        if (la.pathOpen) { i = segs - 1; t = 1.0; }
        else { i = 0; t = 0.0; }
      }
      const int j = (i + 1) % cnt;
      const double dx = static_cast<double>(px[j]) - static_cast<double>(px[i]);
      const double dy = static_cast<double>(tmp[j].y) - static_cast<double>(tmp[i].y);
      const double bulge = 2.0 * t * (1.0 - t) * (5.0 / 6.0) * static_cast<double>(tmp[i].c);
      y = std::clamp(static_cast<double>(px[i]) + dx * t - dy * bulge, 0.0, 1.0);
      y2 = std::clamp(static_cast<double>(tmp[i].y) + dy * t + dx * bulge, 0.0, 1.0);
      return;
    }
    y = tmp[cnt - 1].y;
    if (x <= tmp[0].x) y = tmp[0].y;
    else
      for (int i = 1; i < cnt; ++i)
        if (x <= tmp[i].x) {
          const double w = tmp[i].x - tmp[i - 1].x;
          const double t = w <= 1e-9 ? 1.0 : (x - tmp[i - 1].x) / w;
          y = tmp[i - 1].y + (tmp[i].y - tmp[i - 1].y) * bendCurve(t, tmp[i].c);
          break;
        }
    const double fi = std::clamp(x, 0.0, 1.0) * (cnt - 1);
    const int i0 = std::min(cnt - 1, static_cast<int>(fi)), i1 = std::min(cnt - 1, i0 + 1);
    y2 = px[i0] + (px[i1] - px[i0]) * (fi - i0);
  }
  double lfoRateHz(const Note* n, int l) const {
    double hz;
    if (V(n, lfoP(l, L_Bpm)) >= 0.5f) {
      const int top = lfoRateDivisionCount() - 1;
      double beats;
      if (G(tailP(T_LfoLaw)) >= 0.5f) {
        // Imported synced LFO law (K-398): each straight division band splits into 3 sub-steps
        // (straight / next-faster dotted when Dotted is on / current triplet when Triplets is on).
        const double u = std::clamp(static_cast<double>(V(n, lfoP(l, L_Rate))), 0.0, 1.0);
        const int idx = gl::clampSafe(static_cast<int>(std::floor(u * (top * 3.0) + 0.48)), 0, top * 3);
        const int base = idx / 3, sub = idx % 3;
        beats = lfoRateDivisionBeats(base);
        const bool dot = V(n, lfoP(l, L_Dot)) >= 0.5f, trip = V(n, lfoP(l, L_Trip)) >= 0.5f;
        if (sub == 2 && trip) beats *= 2.0 / 3.0;
        else if (sub >= 1 && dot && base < top) beats = lfoRateDivisionBeats(base + 1) * 1.5;
      } else {
        const int i = gl::clampSafe(static_cast<int>(std::lround(V(n, lfoP(l, L_Rate)) * top)), 0, top);
        beats = lfoRateDivisionBeats(i);
        if (V(n, lfoP(l, L_Dot)) >= 0.5f) beats *= 1.5;
        if (V(n, lfoP(l, L_Trip)) >= 0.5f) beats *= 2.0 / 3.0;
      }
      hz = tempo_ / 60.0 / beats;
    } else {
      hz = lfoHz(V(n, lfoP(l, L_Rate)), V(n, lfoP(l, L_Rate10x)) >= 0.5f);
    }
    const double sc = std::max(0.01f, V(n, G_LfoScale));
    return G(G_LfoScaleRate) >= 0.5f ? hz * sc : hz / sc;
  }
  double divSeconds(double v) const {  // rise / delay: 0 = off, else a tempo division
    const int i = static_cast<int>(std::lround(v * lfoRateDivisionCount()));
    if (i <= 0) return 0;
    return lfoRateDivisionBeats(lfoRateDivisionCount() - i) * 60.0 / tempo_;
  }
  // An LFO that ran unlinked and is read again: its clock moves on by the time it waited. A long
  // wait goes by in a few coarse steps (the phase, its cycle count, a one-shot's end and the chaos
  // state move on through stepLfo as usual), the last quarter second in control-period steps, at
  // most kCatchSteps of them per period (the rest the next periods), so a return costs little.
  static constexpr double kCatchKeep = 0.25;
  static constexpr int kCatchCoarse = 16, kCatchSteps = 256;
  void lfoCatchUp(const Note* n, LfoState& s, int l, double& lag, double step, bool held, bool global) {
    if (lag <= 0) return;
    if (lag > kCatchKeep) {
      const double far = lag - kCatchKeep, d = far / kCatchCoarse;
      for (int i = 0; i < kCatchCoarse; ++i) stepLfo(n, s, l, d, held, global);
      lag = kCatchKeep;
    }
    for (int i = 0; i < kCatchSteps && lag > 1e-12; ++i) {
      const double d = std::min(lag, step);
      stepLfo(n, s, l, d, held, global);
      lag -= d;
    }
    if (lag < 1e-12) lag = 0;
  }
  void stepVitalRand(Note& n, int r, double dt) {
    if (!aux_ || !aux_->model.vital.active || r < 0 || r >= 4) return;
    const auto& cfg = aux_->model.vital.rand[static_cast<size_t>(r)];
    auto& st = n.vrand[r];
    double hz = std::max(0.01, static_cast<double>(cfg.freqHz));
    if (cfg.sync == 1 || cfg.sync == 2 || cfg.sync == 3) {
      double beats = std::max(1.0 / 64.0, static_cast<double>(cfg.tempoBeats));
      if (cfg.sync == 2) beats *= 1.5;
      else if (cfg.sync == 3) beats *= 2.0 / 3.0;
      hz = tempo_ / 60.0 / beats;
    } else if (cfg.sync == 4) {
      hz = 440.0 * std::exp2((n.pitch + cfg.keytrackSemi - 69.0) / 12.0);
    }
    if (cfg.style == 3) {  // Lorenz attractor
      const int steps = std::clamp(static_cast<int>(hz * dt * 160.0) + 1, 1, 48);
      const double h = std::min(0.02, hz * dt * 1.8 / steps);
      for (int i = 0; i < steps; ++i) {
        const double dx = 10.0 * (st.ly - st.lx);
        const double dy = st.lx * (28.0 - st.lz) - st.ly;
        const double dz = st.lx * st.ly - (8.0 / 3.0) * st.lz;
        st.lx += dx * h;
        st.ly += dy * h;
        st.lz += dz * h;
        if (!std::isfinite(st.lx) || !std::isfinite(st.ly) || !std::isfinite(st.lz)) st.lx = 0.1, st.ly = st.lz = 0.0;
      }
      st.val = std::clamp(0.5 + st.lx / 50.0, 0.0, 1.0);
      st.valR = cfg.stereo ? std::clamp(0.5 + st.ly / 50.0, 0.0, 1.0) : st.val;
      return;
    }
    st.phase += hz * dt;
    if (st.phase >= 1.0) {
      st.phase -= std::floor(st.phase);
      st.prev = st.next;
      st.next = rngUni(st.rng);
      st.prevR = st.nextR;
      st.nextR = rngUni(st.rng);
    }
    const double t = std::clamp(st.phase, 0.0, 1.0);
    double u = t;
    if (cfg.style == 0) u = t * t * (3.0 - 2.0 * t);  // Perlin smoothstep
    else if (cfg.style == 1) u = 0.0;                 // Sample & Hold
    else if (cfg.style == 2) u = 0.5 - 0.5 * std::cos(3.14159265358979 * t);  // Sine interp
    st.val = st.prev + (st.next - st.prev) * u;
    st.valR = cfg.stereo ? (st.prevR + (st.nextR - st.prevR) * u) : st.val;
  }

  void stepLfo(const Note* n, LfoState& s, int l, double dt, bool held, bool global) {
    const int type = static_cast<int>(V(n, lfoP(l, L_Type)));
    const int mode = static_cast<int>(V(n, lfoP(l, L_Mode)));
    const bool vitalLfo = aux_ && aux_->model.vital.active && l < 8;
    double hz = lfoRateHz(n, l);
    if (vitalLfo && aux_->model.vital.lfo[static_cast<size_t>(l)].syncMode == 4 && n) {
      hz = 440.0 * std::exp2((n->pitch + aux_->model.vital.lfo[static_cast<size_t>(l)].keytrackSemi - 69.0) / 12.0);
    }
    const bool law = G(tailP(T_LfoLaw)) >= 0.5f;
    if (law && !s.shInit) {
      s.shInit = true;
      if (global) {
        uint32_t sd = 0x51ed27u ^ (static_cast<uint32_t>(l + 1) * 0x9e3779b9u);
        sd ^= sd >> 16;
        sd *= 0x85ebca6bu;
        sd ^= sd >> 13;
        sd *= 0xc2b2ae35u;
        sd ^= sd >> 16;
        s.rng = sd ? sd : 1u;
        s.sh = rngUni(s.rng);
      }
    }
    // imported law (J-203i, measured): times, in beats when the LFO is synced
    // (a Vital LFO's delay and fade are seconds whatever its sync)
    const double unit = !vitalLfo && V(n, lfoP(l, L_Bpm)) >= 0.5f ? 60.0 / tempo_ : 1.0;
    const double delay = law ? lfoLawTime(V(n, lfoP(l, L_Delay))) * unit : divSeconds(V(n, lfoP(l, L_Delay)));
    const double rise = law ? lfoLawTime(V(n, lfoP(l, L_Rise))) * unit : divSeconds(V(n, lfoP(l, L_Rise)));
    s.t += dt;
    double y = 0, yR = 0, y2 = 0;
    if (s.t >= delay) {
      // phase
      if (global || mode == LfoFree) {
        if (V(n, lfoP(l, L_Anchor)) >= 0.5f && playing_) {
          const double cyc = beat_ * hz * 60.0 / tempo_ + lfoStartPhase(n, l);
          if (law) {
            const int cIdx = static_cast<int>(std::floor(cyc));
            if (cIdx != s.cycles) {
              s.cycles = cIdx;
              if (type == LfoSH) s.sh = rngUni(s.rng);
            }
          }
          s.phase = cyc - std::floor(cyc);
        } else {
          s.phase += hz * dt;
        }
      } else if (!s.done) {
        s.phase += hz * dt;
      }
      const int dir = static_cast<int>(V(n, lfoP(l, L_Dir)));
      const double envStart = (law && mode == LfoEnvelope && !global) ? s.envStart : 0.0;
      if (mode == LfoEnvelope && !global) {
        const int loop = aux_->lfo[static_cast<size_t>(l)].loop;
        if (s.phase >= 1.0) {
          if (loop >= 0 && held && loop < static_cast<int>(aux_->lfo[static_cast<size_t>(l)].pts.size())) {
            const double lx = aux_->lfo[static_cast<size_t>(l)].pts[static_cast<size_t>(loop)].x;
            s.phase = lx + std::fmod(s.phase - 1.0, std::max(1e-3, 1.0 - lx));
          } else {
            s.phase = 1.0;
            s.done = true;
          }
        }
      } else if (s.phase >= 1.0) {
        const double c = std::floor(s.phase);
        s.phase -= c;
        s.cycles += static_cast<int>(c);
        if (type == LfoSH) s.sh = rngUni(s.rng);
      }
      double x = s.phase;
      // K-398: live L_Phase matrix modulation shifts the read phase of running LFOs (anchored LFOs
      // already include V(n, L_Phase) via lfoStartPhase above, and imported Envelope LFOs latch Phase at note-on only).
      const bool anchoredRun = (global || mode == LfoFree) && V(n, lfoP(l, L_Anchor)) >= 0.5f && playing_;
      if (!anchoredRun && !(mode == LfoEnvelope && !global && (law || s.done))) {
        const int phK = lfoP(l, L_Phase);
        if (destOf_[static_cast<size_t>(phK)] >= 0) {
          const double phMod = static_cast<double>(V(n, phK) - base_[static_cast<size_t>(phK)]);
          if (phMod != 0.0) {
            x += phMod;
            x -= std::floor(x);
          }
        }
      }
      // swing: alternate cycles stretch / squeeze
      if (V(n, lfoP(l, L_Swing)) >= 0.5f) {
        const double sw = std::clamp(static_cast<double>(G(G_Swing)), 0.05, 0.95);
        x = (s.cycles & 1) ? (x < 1 - sw ? x * 0.5 / (1 - sw) : 0.5 + (x - (1 - sw)) * 0.5 / sw) : (x < sw ? x * 0.5 / sw : 0.5 + (x - sw) * 0.5 / (1 - sw));
      }
      if (law && mode == LfoEnvelope && !global && (dir == 1 || (dir == 2 && (s.cycles & 1)))) {
        // K-398: imported Envelope reverse / ping-pong return sweeps 1.0 -> envStart and holds at envStart.
        x = std::clamp(1.0 - (x - envStart), 0.0, 1.0);
      } else {
        if (dir == 1) x = 1.0 - x;
        else if (dir == 2) x = (s.cycles & 1) ? 1.0 - x : x;
      }
      s.read = x;  // K-538: after phase modulation, swing and direction (the editors' dot is here on the line)
      if (vitalLfo && type == LfoNormal && !aux_->lfo[static_cast<size_t>(l)].pts.empty()) {
        const auto& vl = aux_->model.vital.lfo[static_cast<size_t>(l)];
        const auto& pts = aux_->lfo[static_cast<size_t>(l)].pts;
        // Vital's stereo phase: the left channel reads +stereo/2, the right -stereo/2
        if (std::fabs(vl.stereo) > 1e-4f) {
          double xL = x + 0.5 * static_cast<double>(vl.stereo), xR = x - 0.5 * static_cast<double>(vl.stereo);
          xL -= std::floor(xL);
          xR -= std::floor(xR);
          y = vital::evalLineGenerator(pts, vl.powers, vl.smoothCurve, xL);
          yR = vital::evalLineGenerator(pts, vl.powers, vl.smoothCurve, xR);
        } else {
          y = yR = vital::evalLineGenerator(pts, vl.powers, vl.smoothCurve, x);
        }
        y2 = x;
      } else {
        switch (type) {
          case LfoPath: {
            const LfoAux& la = aux_->lfo[static_cast<size_t>(l)];
            if (!la.path.empty() && (law || hasPathLinks(l))) {
              pathAt(n, l, x, y, y2, law);
            } else if (!la.path.empty()) {
              y = curveAtLaw(la.path, x, false);
              if (!la.pathX.empty()) {
                const double fi = x * (la.pathX.size() - 1);
                const size_t i0 = static_cast<size_t>(fi), i1 = std::min(la.pathX.size() - 1, i0 + 1);
                y2 = la.pathX[i0] + (la.pathX[i1] - la.pathX[i0]) * (fi - i0);
              } else {
                y2 = x;
              }
            } else {
              y = 0.5 + 0.5 * std::sin(kPi2 * x);
              y2 = 0.5 + 0.5 * std::cos(kPi2 * x);
            }
            break;
          }
          case LfoLorenz:
          case LfoRossler: {
            const int steps = std::clamp(static_cast<int>(hz * dt * 200.0) + 1, 1, 64);
            const double h = std::min(0.02, hz * dt * 2.0 / steps);
            for (int i = 0; i < steps; ++i) {
              double dx, dy, dz;
              if (type == LfoLorenz) {
                dx = 10.0 * (s.ly - s.lx), dy = s.lx * (28.0 - s.lz) - s.ly, dz = s.lx * s.ly - 8.0 / 3.0 * s.lz;
              } else {
                dx = -s.ly - s.lz, dy = s.lx + 0.2 * s.ly, dz = 0.2 + s.lz * (s.lx - 5.7);
              }
              s.lx += dx * h, s.ly += dy * h, s.lz += dz * h;
              if (!std::isfinite(s.lx) || !std::isfinite(s.ly) || !std::isfinite(s.lz)) s.lx = 0.1, s.ly = s.lz = 0;
            }
            const double sc = type == LfoLorenz ? 25.0 : 12.0;
            y = std::clamp(0.5 + s.lx / (2 * sc), 0.0, 1.0);
            y2 = std::clamp(0.5 + s.ly / (2 * sc), 0.0, 1.0);
            break;
          }
          case LfoSH:
            y = s.sh;
            // K-398: imported 1D LFOs (Curve / S&H) output 0 on their secondary Y-axis source (only Path/Lorenz/Rossler are 2D).
            y2 = law ? 0.0 : x;
            break;
          default:
            y = lfoShapeAt(n, l, x);
            y2 = law ? 0.0 : x;
            break;
        }
        yR = y;
      }
      if (rise > 0 && s.t - delay < rise) {
        const double r = (s.t - delay) / rise;
        y *= r, yR *= r, y2 *= r;
      }
    }
    // smooth
    const double sm = V(n, lfoP(l, L_Smooth));
    if (sm > 0 && (!law || s.smInit)) {
      // imported law (J-203i, measured on 25..100 %, independent of rate): a fixed time constant;
      // K-398: imported LFOs initialize their smoother at the starting curve value (not 0).
      const double tau = vitalLfo && aux_->model.vital.lfo[static_cast<size_t>(l)].smoothTime > 0.f
                             ? static_cast<double>(aux_->model.vital.lfo[static_cast<size_t>(l)].smoothTime)
                             : law ? 0.00339 / std::pow(std::max(0.025, 1.0 - sm), 1.8)
                                   : sm * sm * 0.5 / std::max(0.05, hz) + 1e-4;
      const double c = 1.0 - std::exp(-dt / std::max(1e-5, tau));
      s.sm += (y - s.sm) * c;
      s.smR += (yR - s.smR) * c;
      s.smY += (y2 - s.smY) * c;
      y = s.sm, yR = s.smR, y2 = s.smY;
    } else {
      s.sm = y, s.smR = yR, s.smY = y2;
      s.smInit = true;
    }
    s.out = y;
    s.outR = yR;
    s.y = y2;
  }

  // ---------------------------------------------------------------- oscillator settings
  // main tuning in semitones (the cents knob; Transpose holds the whole semitones). Imported matrix
  // law: a route moves the source's main tuning knob, which spans -64..+64 semitones, and the sum
  // stops at the ends of that range (fitted and verified against the reference's output: a fixed
  // source at -18.75 % plays two octaves down, 3 % plays 3.84 semitones up, 30 % on +32 stops at +64)
  double tuneSemis(const Note& n) const {
    const double cents = G(G_MasterTune) / 100.0;
    const int d = destOf_[static_cast<size_t>(G_MasterTune)];
    if (!modLaw_ || d < 0 || n.off[d] == 0) return cents;
    const double base = 0.5 + (static_cast<double>(G(G_Transpose)) + cents) / 128.0;
    return cents + 128.0 * (std::clamp(base + static_cast<double>(n.off[d]), 0.0, 1.0) - base);
  }
  double oscPitch(const Note& n, int o) const {
    const bool track = V(&n, oscP(o, O_PitchTrack)) >= 0.5f;
    const int type = static_cast<int>(V(&n, oscP(o, O_Type)));
    // Imported oscillator law (K-398): a wavetable with pitch tracking off anchors at MIDI 0 (8.1758 Hz,
    // unaffected by global transpose), whereas sample/spectral/multisample/granular anchor at MIDI 60.
    const double fixedBase = (G(tailP(T_OscLaw)) >= 0.5f && type == OscWavetable) ? 0.0 : 60.0;
    double p = track ? n.pitch + n.exprPitch : fixedBase;
    const int mode = static_cast<int>(V(&n, oscP(o, O_PitchMode)));
    if (modLaw_ && mode == 3) {
      // Imported law (K-398): PitchMode=Ratio applies PitchRatio + Coarse + Fine and ignores Octave/Semi.
      p += V(&n, oscP(o, O_Fine)) / 100.0 + V(&n, oscP(o, O_Coarse));
    } else {
      double semi = std::round(V(&n, oscP(o, O_Semi)));
      if (mode == 1 && !scaleBuf_.empty()) {  // steps of the scale
        const int st = static_cast<int>(std::lround(semi));
        const int len = static_cast<int>(scaleBuf_.size());
        const int oct = st >= 0 ? st / len : -((-st + len - 1) / len);
        const int idx = ((st % len) + len) % len;
        semi = oct * 12 + scaleBuf_[static_cast<size_t>(idx)];
      }
      p += std::round(V(&n, oscP(o, O_Octave))) * 12.0 + semi + V(&n, oscP(o, O_Fine)) / 100.0 + V(&n, oscP(o, O_Coarse));
    }
    p += bendSemis(n) + tuneSemis(n) + 12.0 * std::log2(std::max(1.f, G(G_ConcertA)) / 440.0);
    const bool vc = G(G_VcA + o) >= 0.5f;
    if (vc) p += n.vc.detune * 0.5 + n.rndDet / 100.0;
    return p;
  }
  double bendSemis(const Note& n) const {
    const float w = std::clamp(G(G_PitchWheel) + wheel_, -1.f, 1.f);
    double s = w >= 0 ? w * G(G_BendUp) : -w * G(G_BendDown);
    if (mpe()) s += chanBend_[n.chan & 15] * G(G_MpeBend);
    return s;
  }
  void panGains(float pan, float& l, float& r) const {
    // centre at unity; the near side rises and the far side falls slightly bowed,
    // so a hard pan is a little louder in total than the centre (+1.4 dB)
    const float a = std::min(std::fabs(pan), 1.f);
    const float nearG = std::sqrt(1.f + 1.76f * a), farG = (1.f - a) * (1.f + 0.15f * a);
    l = pan > 0 ? farG : nearG;
    r = pan > 0 ? nearG : farG;
  }
  // The scan rate of layer o (granular): the knob, tempo-synced over the sample's start..end, keyed.
  template <class Src>
  float scanRate(const Note& n, int o, const Src* src) const {
    double scan = V(&n, oscP(o, O_ScanRate));
    if (V(&n, oscP(o, O_ScanSync)) >= 0.5f && src && src->sample) {
      // tempo scan: the start..end range passes once per division (the rate knob sets direction and multiplies)
      const double secs = src->sample->seconds() * std::max(0.01, static_cast<double>(V(&n, oscP(o, O_End)) - V(&n, oscP(o, O_Start))));
      const double divSec = divisionBeats(static_cast<int>(V(&n, oscP(o, O_ScanBpm)))) * 60.0 / tempo_;
      scan *= secs / std::max(1e-3, divSec);
    }
    if (V(&n, oscP(o, O_ScanKey)) >= 0.5f) scan *= std::exp2((n.pitch - 60.0) / 12.0);
    if (aux_ && aux_->model.osc[static_cast<size_t>(o)].scanRange > 0)
      scan *= std::exp2(static_cast<double>(aux_->model.osc[static_cast<size_t>(o)].scanRange));
    return static_cast<float>(scan);
  }
  void oscSettings(const Note& n, int o, OscSet& s) const {
    s.on = V(&n, oscP(o, O_Enable)) >= 0.5f;
    s.silent = false;
    double fold = 0;  // semitones (FOLD: keys outside the zone move into it by octaves)
    if (s.on) {
      const float kmin = std::round(V(&n, oscP(o, O_KeyMin))), kmax = std::round(V(&n, oscP(o, O_KeyMax)));
      const float vmin = V(&n, oscP(o, O_VelMin)), vmax = V(&n, oscP(o, O_VelMax));
      const float v127 = n.vel * 127.f;
      float key = static_cast<float>(n.key);
      if ((key < kmin || key > kmax) && V(&n, oscP(o, O_MapFold)) >= 0.5f && kmax >= kmin) {
        while (key < kmin) key += 12, fold += 12;
        while (key > kmax) key -= 12, fold -= 12;
        if (key < kmin) key = static_cast<float>(n.key), fold = 0;  // zone narrower than an octave: no fold fits
      }
      if (key < kmin || key > kmax || v127 < vmin - 0.5f || v127 > vmax + 0.5f) {
        if (V(&n, oscP(o, O_MapWarp)) >= 0.5f) s.silent = true;
        else s.on = false;
      }
    }
    if (!s.on) {  // an off layer plays nothing: its settings are made when it is on again
      s.type = static_cast<int>(V(&n, oscP(o, O_Type)));
      if (s.type == OscGranular) s.scan = scanRate(n, o, &aux_->osc[static_cast<size_t>(o)]);  // its scan moves on as before
      return;
    }
    s.type = static_cast<int>(V(&n, oscP(o, O_Type)));
    s.src = &aux_->osc[static_cast<size_t>(o)];
    s.mip = s.src->mip.get();
    if (!s.mip) {
      const int t = static_cast<int>(V(&n, oscP(o, O_Table)));
      const auto& fm = factoryMips();
      s.mip = fm[static_cast<size_t>(gl::clampSafe(t - 1, 0, static_cast<int>(fm.size()) - 1))].get();
    }
    s.srv = srv_;
    s.pitch = oscPitch(n, o) + fold;
    // Imported multisample law (K-398): zone lookup tracks key + Octave*12 + Semi (excluding CoarsePit).
    s.zoneKey = std::clamp(n.key + static_cast<int>(std::lround(fold + std::round(V(&n, oscP(o, O_Octave))) * 12.0 +
                                                                std::round(V(&n, oscP(o, O_Semi))))),
                           0, 127);
    double hz = 440.0 * std::exp2((s.pitch - 69.0) / 12.0);
    const int mode = static_cast<int>(V(&n, oscP(o, O_PitchMode)));
    if ((mode == 2 || mode == 3) && aux_) {
      const int ps = aux_->model.osc[static_cast<size_t>(o)].pitchSource;
      if (ps == 4) {
        const double sp = (V(&n, subP(S_PitchTrack)) >= 0.5f ? n.pitch + n.exprPitch : 60.0) +
                          std::round(V(&n, subP(S_Octave))) * 12.0 + V(&n, subP(S_Coarse)) + bendSemis(n) +
                          tuneSemis(n) + (G(G_VcS) >= 0.5f ? n.vc.detune * 0.5 + n.rndDet / 100.0 : 0.0);
        hz = 440.0 * std::exp2((sp - 69.0) / 12.0);
      } else if (ps >= 0 && ps < kOscs && ps != o) {
        hz = 440.0 * std::exp2((oscPitch(n, ps) + fold - 69.0) / 12.0);
      }
    }
    const double ratio = V(&n, oscP(o, O_Ratio));
    if (mode == 3) hz *= ratio;
    else if (mode == 2) hz *= ratio >= 1 ? std::round(ratio) : 1.0 / std::round(1.0 / std::max(0.01, ratio));
    hz += V(&n, oscP(o, O_HzOffset));
    s.hz = hz;
    s.pitch = 69.0 + 12.0 * std::log2(std::max(0.01, std::fabs(hz)) / 440.0);
    const int U = std::clamp(static_cast<int>(std::lround(V(&n, oscP(o, O_Unison)))), 1, kMaxUnison);
    s.unison = U;
    const float detune = V(&n, oscP(o, O_UniDetune));
    const float range = V(&n, oscP(o, O_UniRange));
    const float spread = detune * detune * range;
    const float blend = V(&n, oscP(o, O_UniBlend)), width = V(&n, oscP(o, O_UniWidth)), span = V(&n, oscP(o, O_UniSpan));
    const int dmode = static_cast<int>(V(&n, oscP(o, O_DetuneMode)));
    const int stack = static_cast<int>(V(&n, oscP(o, O_UniStack)));
    const int rot = static_cast<int>(std::lround(V(&n, oscP(o, O_UniRotate)) * U));
    const bool vc = G(G_VcA + o) >= 0.5f;
    const float pan = std::clamp(V(&n, oscP(o, O_Pan)) + (vc ? n.vc.pan + n.rndPan : 0.f), -1.f, 1.f);
    float pl0, pr0;
    panGains(pan, pl0, pr0);
    float gsum = 0;
    const bool altMix = V(&n, tailP(T_UniMix)) >= 0.5f;
    // Alternating: each voice drops 0.25 dB per voice from -6.45 dB; two voices sit at -2 dB
    const float uniLevel = std::pow(10.f, (-6.45f - 0.25f * static_cast<float>(U)) / 20.f), altTwo = 0.794f;
    const bool vitalOsc = aux_ && aux_->model.vital.active;
    const VitalOscExt* vo = vitalOsc ? &aux_->model.vital.osc[static_cast<size_t>(o)] : nullptr;
    for (int u = 0; u < U; ++u) {
      const int ui = (u + rot) % U;
      float t = U == 1 ? 0.f : -1.f + 2.f * static_cast<float>(ui) / static_cast<float>(U - 1);
      float td = t;
      if (vo && std::fabs(vo->detunePower) > 1e-3f) {
        const float mag = static_cast<float>(vitalPowerScale(static_cast<double>(std::fabs(t)), vo->detunePower));
        td = t < 0 ? -mag : mag;
      } else {
        switch (dmode) {
          case 1: td = (t < 0 ? -1.f : 1.f) * std::pow(std::fabs(t), 0.7f); break;
          case 2: td = (t < 0 ? -1.f : 1.f) * (std::exp2(std::fabs(t) * 3.f) - 1.f) / 7.f; break;
          case 3: td = t == 0 ? 0.f : (t < 0 ? -1.f : 1.f) * (1.f - std::fabs(t) * 0.5f); break;
          case 4: td = U == 1 ? 0.f : n.uniRand[o][u]; break;
          default: break;
        }
      }
      float semis = spread * (td + span) / (1.f + std::fabs(span));
      // stacking
      if (vo && vo->stackStyle > 0) {
        switch (vo->stackStyle) {
          case 1: if (U > 1 && u == U / 2) semis -= 12.f; break;  // Center Drop 12
          case 2: if (U > 1 && u == U / 2) semis -= 24.f; break;  // Center Drop 24
          case 3: semis += (u & 1) ? 12.f : 0.f; break;           // Octave
          case 4: semis += static_cast<float>(u % 3) * 12.f; break; // 2x Octave
          case 5: { static const float st[3] = {0, 7, 12}; semis += st[u % 3]; break; }      // Power Chord
          case 6: { static const float st[4] = {0, 4, 7, 12}; semis += st[u % 4]; break; }   // Major Chord
          case 7: { static const float st[4] = {0, 3, 7, 12}; semis += st[u % 4]; break; }   // Minor Chord
          case 8: semis += static_cast<float>(12.0 * std::log2(static_cast<double>(u + 1))); break;     // Harmonics
          case 9: semis += static_cast<float>(12.0 * std::log2(static_cast<double>(2 * u + 1))); break; // Odd Harmonics
          default: break;
        }
      } else {
        // symmetric center-outward pairs: the center voice / pair stays unshifted for octave / fifth stacks
        const int pair = (U & 1) ? std::abs(ui - U / 2) : (ui < U / 2 ? (U / 2 - 1 - ui) : (ui - U / 2));
        switch (stack) {
          case 1: semis += static_cast<float>(pair % 2) * 12.f; break;
          case 2: semis += static_cast<float>(pair % 3) * 12.f; break;
          case 3: semis += static_cast<float>(pair % 4) * 12.f; break;
          case 4: semis += (pair & 1) ? 19.f : 0.f; break;
          case 5: { static const float st[4] = {0, 7, 12, 19}; semis += st[pair % 4]; break; }
          case 6: { static const float st[6] = {0, 7, 12, 19, 24, 31}; semis += st[pair % 6]; break; }
          case 7: if (U > 1 && pair == 0) semis -= 12.f; break;
          case 8: if (U > 1 && pair == 0) semis -= 24.f; break;
          default: break;
        }
      }
      s.det[u] = semis;
      s.inc[u] = hz * std::exp2(semis / 12.0) / srv_;
      s.uw[u] = t;
      const bool center = U == 1 || (U & 1 ? u == U / 2 : (u == U / 2 || u == U / 2 - 1));
      if (altMix && U > 1) {
        // Alternating mix: voices below the middle go right, left, right... from the lowest,
        // voices above it left, right, left... from the highest; an odd count's centre voice
        // plays in both channels. Width moves the side voices in from hard left/right.
        const bool mid = (U & 1) && ui == U / 2, pair = !(U & 1) && (ui == U / 2 || ui == U / 2 - 1);
        const bool upper = 2 * ui > U - 1;
        const int j = upper ? U - 1 - ui : ui;
        const bool left = upper ? (j % 2 == 0) : (j % 2 == 1);
        float g;
        if (U == 2) g = altTwo;
        else g = uniLevel * (mid ? uniTab(kAltCentre, blend) : pair ? kAltPair * uniTab(kAltCentre, blend) : uniTab(kAltSide, blend));
        float l = 1.f, r = 1.f;
        if (!mid) {
          const float w = std::min(std::fabs(width), 1.f);
          const float nearG = 0.398f + 0.602f * std::pow(w, 1.2f), farG = 0.398f * std::pow(1.f - w, 1.25f);
          const bool toL = width < 0 ? !left : left;
          l = toL ? nearG : farG;
          r = toL ? farG : nearG;
        }
        s.pl[u] = g * l * pl0;
        s.pr[u] = g * r * pr0;
        continue;
      }
      if (vo) {
        // Vital's unison: voices come in up/down pairs by distance from the centre (an odd count's
        // centre voice plays in both lanes). Above two voices the innermost pair sits at
        // 1 - 0.6 blend and the rest at 0.6 (1 - (1 - blend)^2), power-normalised per pair; each
        // pair's lower voice alternates lanes, and stereo spread is an equal-power lane crossfade.
        float cg = 1.f, dg = 0.f;
        if (U > 2) {
          const float b = std::clamp(blend, 0.f, 1.f);
          const float c = 1.f - 0.6f * b, d = 0.6f * (1.f - (1.f - b) * (1.f - b));
          const float sq = std::sqrt(c * c + d * d * static_cast<float>((U + 1) / 2 - 1));
          cg = c / sq, dg = d / sq;
        }
        const int idx = U == 1 ? 0 : static_cast<int>(std::lround((std::fabs(t) * static_cast<float>(U - 1) - ((U & 1) ? 0.f : 1.f)) * 0.5f));
        const float a = (std::clamp(width, 0.f, 1.f) * 0.5f + 0.5f) * 1.57079633f;
        const float own = std::sin(a), other = std::cos(a);
        float l, r;
        if ((U & 1) && idx == 0) {
          l = r = own + other;
        } else {
          const bool inLeft = (t < 0) == (idx % 2 == 0);  // the innermost pair plays its lower voice on the left
          l = inLeft ? own : other;
          r = inLeft ? other : own;
        }
        const float g = idx == 0 ? cg : dg;
        s.pl[u] = g * l * pl0;
        s.pr[u] = g * r * pr0;
        continue;
      }
      const float g = center ? 1.f - blend * 0.5f : blend;
      // unison spread: linear balance (the main pan's curve would lift a wide unison)
      const float up = std::clamp(t * width, -1.f, 1.f);
      const float l = up > 0 ? 1.f - up : 1.f, r = up < 0 ? 1.f + up : 1.f;
      s.pl[u] = g * l * pl0;
      s.pr[u] = g * r * pr0;
      gsum += g * g;
    }
    float norm = (altMix && U > 1) || vo ? 1.f : gsum > 0 ? 1.f / std::sqrt(gsum) : 1.f;
    // mapped law: a multisample's unison voices skip the stack's level drop, so two voices play
    // 6.7 dB and sixteen 10.2 dB over a wavetable's stack (fitted and verified against the reference's output on three maps, any blend or velocity)
    if (U > 1 && s.type == OscMultisample && G(tailP(T_MsLaw)) >= 0.5f) norm *= std::pow(10.f, (6.2f + 0.25f * static_cast<float>(U)) / 20.f);
    for (int u = 0; u < U; ++u) s.pl[u] *= norm, s.pr[u] *= norm;
    s.wtPos = V(&n, oscP(o, O_WtPos));
    s.uniWt = V(&n, oscP(o, O_UniWtPos));
    s.uniW1 = V(&n, oscP(o, O_UniWarp1));
    s.uniW2 = V(&n, oscP(o, O_UniWarp2));
    s.w1 = static_cast<int>(V(&n, oscP(o, O_Warp1Mode)));
    s.w2 = static_cast<int>(V(&n, oscP(o, O_Warp2Mode)));
    if (!warpAllowed(s.type, s.w1)) s.w1 = 0;
    if (!warpAllowed(s.type, s.w2)) s.w2 = 0;
    s.a1 = V(&n, oscP(o, O_Warp1));
    s.a2 = V(&n, oscP(o, O_Warp2));
    s.v1 = V(&n, oscP(o, O_Warp1Var));
    s.v2 = V(&n, oscP(o, O_Warp2Var));
    s.smooth = V(&n, oscP(o, O_Smooth)) >= 0.5f;
    s.s1 = G(G_S1Mode) >= 0.5f;
    s.law = G(tailP(T_OscLaw)) >= 0.5f;
    if (vo) {
      s.vitalDistType = vo->distType;
      s.vitalDistAmt = std::clamp(vo->distAmount + n.vOff[4 + o], 0.f, 1.f);
      s.vitalDistPhase = std::clamp(V(&n, oscP(o, O_Warp1Var)), 0.f, 1.f);  // the importer mirrors distortion_phase here (modulatable)
      s.vitalDistSpread = vo->distSpread;
      s.vitalSpecType = vo->specType;
      s.vitalSpecAmt = std::clamp(vo->specAmount + n.vOff[1 + o], 0.f, 1.f);
      s.vitalSpecSpread = vo->specSpread;
      s.vitalRandPhase = vo->randPhaseVital;
    } else {
      s.vitalDistType = 0;
      s.vitalSpecType = 0;
      s.vitalRandPhase = false;
    }
    s.start = V(&n, oscP(o, O_Start));
    s.end = V(&n, oscP(o, O_End));
    s.reverse = V(&n, oscP(o, O_Reverse)) >= 0.5f;
    s.scanSync = V(&n, oscP(o, O_ScanSync)) >= 0.5f || (aux_ && aux_->model.osc[static_cast<size_t>(o)].scanBpmRate);
    s.scan = scanRate(n, o, s.src);
    s.granLaw = G(tailP(T_GranLaw)) >= 0.5f;
    s.position = (s.type == OscGranular && s.granLaw)
                     ? std::clamp(V(&n, oscP(o, O_Position)), 0.f, 1.f)
                     : std::clamp(V(&n, oscP(o, O_Position)) + static_cast<float>(n.scan[o]), 0.f, 1.f);
    s.loopMode = static_cast<int>(V(&n, oscP(o, O_LoopMode)));
    s.loopStart = V(&n, oscP(o, O_LoopStart));
    s.loopEnd = V(&n, oscP(o, O_LoopEnd));
    s.loopXfade = V(&n, oscP(o, O_LoopXfade));
    s.relLoop = V(&n, oscP(o, O_RelLoop)) >= 0.5f;
    s.slice = static_cast<int>(std::lround(V(&n, oscP(o, O_Slice))));
    s.sliceMode = static_cast<int>(V(&n, oscP(o, O_SliceMode)));
    s.sliceKey = aux_ && aux_->model.osc[static_cast<size_t>(o)].sliceKey;
    s.pitchTrack = V(&n, oscP(o, O_PitchTrack)) >= 0.5f;
    s.sliceRootKey = (aux_ && aux_->model.osc[static_cast<size_t>(o)].sliceRoot >= 0)
                         ? aux_->model.osc[static_cast<size_t>(o)].sliceRoot
                         : static_cast<int>(std::lround(V(&n, oscP(o, O_KeyMin))));
    s.manualPos = aux_ && aux_->model.osc[static_cast<size_t>(o)].manualPos;
    // granular density / length modes
    const int dm = static_cast<int>(V(&n, oscP(o, O_GDensMode)));
    s.densMode = dm;
    const int lm = static_cast<int>(V(&n, oscP(o, O_GLenMode)));
    const float dv = V(&n, oscP(o, O_GDensity)), lv = V(&n, oscP(o, O_GLength));
    s.lengthMs = static_cast<float>(lm == 1 ? divisionBeats(static_cast<int>(std::lround((1 - lv) * 15))) * 60000.0 / tempo_
                                    : lm == 2 ? std::max(2.0, lv * (s.src && s.src->sample ? s.src->sample->seconds() * 1000.0 : 500.0))
                                              : grainLengthMs(lv));
    s.density = static_cast<float>(dm == 1 ? tempo_ / 60.0 / divisionBeats(static_cast<int>(std::lround((1 - dv) * 15)))
                                   : dm == 2 ? (1.0 + dv * 15.0) / (s.lengthMs * 0.001) : grainDensity(dv));
    s.granLaw = G(tailP(T_GranLaw)) >= 0.5f;
    if (s.granLaw) {  // Imported granular law: free density 1000 v^4 / s, free length 10 v^4 s
      if (dm == 0) s.density = static_cast<float>(std::max(0.05, grainDensityImp(dv)));
      if (lm == 0) s.lengthMs = static_cast<float>(std::max(1.0, grainLengthMsImp(lv)));
      if (lm == 2) {  // a share of the grain spacing: 5 + 795 v^2 % below the middle, 800 v^2 % above
        const double pct = lv < 0.5f ? 5.0 + 795.0 * lv * lv : 800.0 * lv * lv;
        s.lengthMs = static_cast<float>(std::max(1.0, pct * 10.0 / std::max(0.05f, s.density)));
      }
      if (dm == 2) s.density = static_cast<float>(std::max(0.05, 30.0 * dv / (s.lengthMs * 0.001)));
    }
    s.grReverse = V(&n, oscP(o, O_GReverse));
    s.winShape = static_cast<int>(V(&n, oscP(o, O_GWinShape)));
    s.winSkew = V(&n, oscP(o, O_GWinSkew));
    s.winParam = V(&n, oscP(o, O_GWinParam));
    for (int i = 0; i < 10; ++i) s.rnd[i] = V(&n, oscP(o, O_GRndOffset + i));
    s.maxGrains = static_cast<int>(std::lround(V(&n, oscP(o, O_GMaxGrains))));
    s.grTrig = static_cast<int>(V(&n, oscP(o, O_GTrig)));
    s.sCut = V(&n, oscP(o, O_SCut));
    s.sMix = V(&n, oscP(o, O_SMix));
    s.sLo = V(&n, oscP(o, O_SLo));
    s.sHi = V(&n, oscP(o, O_SHi));
    s.phaseLock = V(&n, oscP(o, O_SPhaseLock)) >= 0.5f;
    s.transients = V(&n, oscP(o, O_STransients)) >= 0.5f;
    s.timbre = V(&n, oscP(o, O_MTimbre));
    s.velTrack = V(&n, oscP(o, O_MVelTrack));
    s.msLaw = G(tailP(T_MsLaw)) >= 0.5f;
    s.msVelOv = s.msLaw && aux_ && aux_->model.osc[static_cast<size_t>(o)].velTrackOv;
    s.msOv = s.msLaw && V(&n, oscP(o, O_MEnvOn)) >= 0.5f;
    if (s.msOv) {
      s.ovDelay = static_cast<float>(envTime(V(&n, oscP(o, O_MDelay)))), s.ovAttack = static_cast<float>(envTime(V(&n, oscP(o, O_MAttack))));
      s.ovHold = static_cast<float>(envTime(V(&n, oscP(o, O_MHold)))), s.ovDecay = static_cast<float>(envTime(V(&n, oscP(o, O_MDecay))));
      s.ovSustain = V(&n, oscP(o, O_MSustain)), s.ovRelease = static_cast<float>(envTime(V(&n, oscP(o, O_MRelease))));
    }
  }

  // ---------------------------------------------------------------- one note, one control period
  // Control part: LFOs, glide, matrix, oscillator / filter / routing settings for `period` samples.
  void controlNote(Note& n, int period) {
    const bool firstCtl = !n.hasCtl;
    n.hasCtl = true;
    Ctl& c = n.ctl;
    const double dtSec = static_cast<double>(period) / sr_;
    if (aux_ && n.clipSlot >= 0 && n.clipSlot < kClipSlots) {
      if (!firstCtl) {
        const ClipSlot& cs = aux_->model.clip[static_cast<size_t>(n.clipSlot)];
        double rate = cs.rate * std::pow(2.0, std::round(GV(G_ClipRate) * 3.0));
        if (cs.trip) rate *= 1.5;
        if (cs.dot) rate /= 1.5;
        n.clipAge += (cs.bpm ? tempo_ / 60.0 : 2.0) * rate * dtSec;
      }
      evalClipExpr(n);
    }
    // LFOs
    for (int l = 0; l < kLfos; ++l)
      if (G(lfoP(l, L_Mono)) < 0.5f) {
        if (viewed_ || (lfoUsed_ >> l & 1u)) {
          lfoCatchUp(&n, n.lfo[l], l, n.lfoLag[l], dtSec, n.held, false);
          stepLfo(&n, n.lfo[l], l, dtSec, n.held, false);
        } else {
          n.lfoLag[l] += dtSec;  // unlinked: only its clock runs
        }
      }
    if (aux_ && aux_->model.vital.active)
      for (int r = 0; r < 4; ++r) stepVitalRand(n, r, dtSec);
    // glide
    if (n.glideLeft > 0) {
      n.glideLeft = std::max(0.0, n.glideLeft - dtSec);
      double t = n.glideTotal > 0 ? 1.0 - n.glideLeft / n.glideTotal : 1.0;
      const float c = G(G_PortaCurve);
      // imported curve law: the remaining distance follows the segment bend of the curve value
      if (n.glideLinear) {
      } else if (std::fabs(c) > 1e-3f && G(tailP(T_LfoLaw)) >= 0.5f) t = 1.0 - bankBend(1.0 - t, c);
      else if (std::fabs(c) > 1e-3f) t = bendCurve(t, c);
      n.pitch = n.glideFrom + (n.glideTarget - n.glideFrom) * t;
    }
    // matrix
    evalMatrix(&n, n.off, static_cast<float>(dtSec));
    // K-398: matrix-driven RetriggerState triggers target modules on rising ceiling crossing (>= 0.97, hysteresis < 0.5).
    if (retrigUsed_ != 0 && !firstCtl) {
      for (int r = 0; r < kRetrigs; ++r) {
        if (!(retrigUsed_ & (1u << r))) continue;
        const float rv = V(&n, retrigP(r));
        const bool prev = (n.retrigHi & (1u << r)) != 0;
        const bool hi = prev ? (rv >= 0.5f) : (rv >= 0.97f);
        if (hi && !prev) {
          if (r == 0) retrigger(n, false);
          else if (r >= 1 && r <= 3) startOsc(n, r - 1);
          else if (r == 4) n.sub.ph = V(&n, subP(S_Phase));
          else if (r == 5) startNoise(n);
          else if (r >= 6 && r <= 8) startEnv(n, r - 5);
          else if (r >= 9 && r < kRetrigs) {
            const int l = r - 9;
            if (G(lfoP(l, L_Mono)) < 0.5f) startLfo(n, l);
          }
        }
        if (hi) n.retrigHi |= 1u << r;
        else n.retrigHi &= ~(1u << r);
      }
    }
    // settings
    OscSet* os = c.os;
    for (int o = 0; o < kOscs; ++o) {
      oscSettings(n, o, os[o]);
      // K-485, imported matrix law: a routed initial phase keeps moving the wavetable phase while its source moves
      // (measured: LFO 1 at 50 % on it bends key 60 by +-2 Hz, the phase's rate of change; a constant source only
      // offsets the start). Spread over the control period's oversampled frames.
      os[o].phaseRamp = 0;
      if (modLaw_ && os[o].type == OscWavetable && destOf_[static_cast<size_t>(oscP(o, O_Phase))] >= 0) {
        const double cur = V(&n, oscP(o, O_Phase));
        if (firstCtl) {
          n.osc[o].shiftPhase(cur - n.livePh[o]);  // the note starts at its routed phase
          n.livePh[o] = n.phTgt[o] = cur;
          n.phGlide[o] = false;
        } else {
          // K-485 round 2 (measured): a jump of the source (over 0.02 cycles in one control period: a vertical LFO step,
          // an envelope attack) is not applied at once; the phase glides toward its routed value on a one-pole of
          // 80 ms and locks back onto it once the moving target crosses it. Smooth movement is followed exactly.
          double y = cur;
          const double e0 = n.phTgt[o] - n.livePh[o];
          const bool was = n.phGlide[o];
          if (!was && std::fabs(cur - n.phTgt[o]) > 0.02) n.phGlide[o] = true;
          if (n.phGlide[o]) {
            y = n.livePh[o] + (cur - n.livePh[o]) * (1.0 - std::exp(-dtSec / 0.08));
            if ((was && e0 * (cur - n.livePh[o]) <= 0) || std::fabs(cur - y) < 1e-5) y = cur, n.phGlide[o] = false;
          }
          os[o].phaseRamp = (y - n.livePh[o]) / static_cast<double>(std::max(1, period * os_));
          n.livePh[o] = y;
          n.phTgt[o] = cur;
        }
      }
      // granular scan through the source (classic law only; imported granLaw scans natively in OscVoice)
      if (os[o].type == OscGranular && !os[o].granLaw) n.scan[o] += os[o].scan * dtSec * 0.1;
      if (n.scan[o] > 1) n.scan[o] -= 1;
      if (n.scan[o] < -1) n.scan[o] += 1;
    }
    float* lev = c.lev;
    float* pl = c.pl;
    float* pr = c.pr;
    for (int o = 0; o < kOscs; ++o) {
      float g = static_cast<float>(levelGain(V(&n, oscP(o, O_Level))));
      if (os[o].type == OscMultisample && !os[o].msLaw) g *= 1.f - os[o].velTrack + os[o].velTrack * n.vel;
      lev[o] = g;
      pl[o] = pr[o] = 1;
    }
    const float subV127 = n.vel * 127.f;
    c.subOn = V(&n, subP(S_Enable)) >= 0.5f &&
              (!aux_ || (n.key >= aux_->model.subKeyMin && n.key <= aux_->model.subKeyMax &&
                         subV127 >= static_cast<float>(aux_->model.subVelMin) - 0.5f &&
                         subV127 <= static_cast<float>(aux_->model.subVelMax) + 0.5f));
    c.noiseOn = V(&n, noiseP(N_Enable)) >= 0.5f;
    double nFold = 0;  // J-215: semitones the noise's key range moves the key by (FOLD)
    {
      const float kmin = std::round(V(&n, tailP(T_NKeyMin))), kmax = std::round(V(&n, tailP(T_NKeyMax)));
      if (static_cast<float>(n.key) < kmin || static_cast<float>(n.key) > kmax) {
        if (V(&n, tailP(T_NKeyFold)) >= 0.5f && kmax >= kmin) {
          // the key wraps into the range, its width in keys at a time (measured against the reference: range 60..72, key 36 plays as 62, 48 as 61, 84 as 71)
          const int lo = static_cast<int>(kmin), width = static_cast<int>(kmax - kmin) + 1;
          const int d = ((n.key - lo) % width + width) % width;
          nFold = static_cast<double>(lo + d - n.key);
        } else {
          c.noiseOn = false;
        }
      }
    }
    lev[3] = static_cast<float>(levelGain(V(&n, noiseP(N_Level))));
    lev[4] = static_cast<float>(levelGain(V(&n, subP(S_Level))));
    panGains(V(&n, noiseP(N_Pan)) + (G(G_VcN) >= 0.5f ? n.vc.pan + n.rndPan : 0.f), pl[3], pr[3]);
    panGains(V(&n, subP(S_Pan)) + (G(G_VcS) >= 0.5f ? n.vc.pan + n.rndPan : 0.f), pl[4], pr[4]);
    c.subShape = static_cast<int>(V(&n, subP(S_Shape)));
    c.subLaw = G(tailP(T_OscLaw)) >= 0.5f;
    const double subPitch = (V(&n, subP(S_PitchTrack)) >= 0.5f ? n.pitch + n.exprPitch : 60.0) + std::round(V(&n, subP(S_Octave))) * 12.0 + V(&n, subP(S_Coarse)) + bendSemis(n) +
                            tuneSemis(n) + (G(G_VcS) >= 0.5f ? n.vc.detune * 0.5 + n.rndDet / 100.0 : 0.0);
    c.subInc = 440.0 * std::exp2((subPitch - 69.0) / 12.0) / srv_;
    const int nType = static_cast<int>(V(&n, noiseP(N_Type)));
    const auto& fnz = factoryNoises();
    c.nsrc = nType >= 1 && nType - 1 < static_cast<int>(fnz.size()) ? &fnz[static_cast<size_t>(nType - 1)] : nullptr;
    c.nfile = nType == 0 && aux_->noiseFile ? aux_->noiseFile.get() : nullptr;
    const bool nLaw = G(tailP(T_NoiseLaw)) >= 0.5f;  // J-215: the imported noise pitch law
    const double nRoot = c.nfile && !nLaw ? c.nfile->sampleRate : 44100.0;
    // J-215: a key-tracking noise follows the played pitch like the oscillators do: glide, the fold
    // of its key range, the pitch wheel and the main tuning's cents (measured against the reference's output); a fixed noise ignores all of them
    const bool nTrack = V(&n, noiseP(N_PitchTrack)) >= 0.5f;
    double nPitch;
    if (nTrack || !nLaw) {
      nPitch = (nTrack ? n.pitch - 60.0 + nFold + bendSemis(n) + tuneSemis(n) : 0.0) + V(&n, noiseP(N_Pitch)) + V(&n, noiseP(N_Fine));
    } else {
      // the imported law, fixed noise: Pitch is the knob position (modulation included), on a curve
      // of 96 semitones per unit above the centre and 384 below it; Fine 0.96 / 0.6 semitones
      const double x = std::clamp(0.5 + V(&n, noiseP(N_Pitch)) / 128.0, 0.0, 1.0);
      nPitch = (x > 0.5 ? 96.0 : 384.0) * (x - 0.5) + (x > 0.5 ? 0.6 : 0.96) * V(&n, noiseP(N_Fine));
    }
    c.nRate = std::exp2(nPitch / 12.0) * nRoot / srv_;
    c.nOne = V(&n, noiseP(N_OneShot)) >= 0.5f;
    c.nColor = V(&n, noiseP(N_Color));
    c.nGeiger = nLaw && c.nsrc && nType == kNoiseGeiger;
    c.nWhite = nLaw && c.nsrc && nType == kNoiseWhite;
    c.nLinear = nLaw;
    {
      // J-201 noise tone: a 2-pole Butterworth low-pass (tone < 0) or high-pass (tone > 0); the
      // corner follows the source's tone knob law: low-pass 2000 Hz * 2^(21.5 (x - 0.3)),
      // high-pass 430 Hz * 2^(21.5 (x - 0.7)), x = 0.5 + tone / 2 (measured on white noise).
      // K-398: on imported Geiger noise, T_NoiseTone carries the click-density control (0..1) directly.
      const float tone = std::clamp(V(&n, tailP(T_NoiseTone)), -1.f, 1.f);
      c.nGeigerColor = 0.5f + 0.5f * tone;
      c.nTone = !c.nGeiger && std::fabs(tone) > 1e-4f;
      if (c.nTone) {
        const double x = 0.5 + 0.5 * tone;
        const bool hp = tone > 0;
        const double fc = hp ? 430.0 * std::exp2(21.5 * (x - 0.7)) : 2000.0 * std::exp2(21.5 * (x - 0.3));
        const double w = 2.0 * 3.14159265358979323846 * gl::clampSafe(fc, 5.0, 0.45 * srv_) / srv_;
        const double cw = std::cos(w), al = std::sin(w) / (2.0 * 0.70710678118654752), a0 = 1.0 + al;
        const double b0 = hp ? (1.0 + cw) * 0.5 : (1.0 - cw) * 0.5, b1 = hp ? -(1.0 + cw) : 1.0 - cw;
        c.nTk[0] = static_cast<float>(b0 / a0), c.nTk[1] = static_cast<float>(b1 / a0), c.nTk[2] = static_cast<float>(b0 / a0);
        c.nTk[3] = static_cast<float>(-2.0 * cw / a0), c.nTk[4] = static_cast<float>((1.0 - al) / a0);
      }
    }
    // routing
    int* dest = c.dest;
    float* bal2 = c.bal2;
    float* b1 = c.b1;
    float* b2 = c.b2;
    for (int r = 0; r < kRoutes; ++r) {
      dest[r] = static_cast<int>(V(&n, routeP(r, R_Dest)));
      c.raw[r] = G(tailP(T_RawA + r)) >= 0.5f;
      bal2[r] = (V(&n, routeP(r, R_Balance)) + 1.f) * 0.5f;
      b1[r] = V(&n, routeP(r, R_Bus1));
      b2[r] = V(&n, routeP(r, R_Bus2));
    }
    // filters
    bool* fOn = c.fOn;
    float* fMix = c.fMix;
    float* fLev = c.fLev;
    const bool vitalOn = aux_ && aux_->model.vital.active;
    for (int f = 0; f < kFilters; ++f) {
      fOn[f] = V(&n, filtP(f, F_Enable)) >= 0.5f;
      const int type = static_cast<int>(V(&n, filtP(f, F_Type)));
      // a Vital filter keeps its formant X / Y apart (they hold the formant position, not a cutoff / res push)
      const bool boost = G(tailP(T_DriveMode)) >= 0.5f || (vitalOn && aux_->model.vital.filt[static_cast<size_t>(f)].active);
      const float fx = V(&n, filtP(f, F_X)), fy = V(&n, filtP(f, F_Y));
      double cutN = V(&n, filtP(f, F_Freq)) + (boost ? 0.0 : fx * 0.25f);
      double hz = cutoffHz(std::clamp(cutN, 0.0, 1.0));
      const VitalFiltExt* vf = (vitalOn && aux_->model.vital.filt[static_cast<size_t>(f)].active)
                                   ? &aux_->model.vital.filt[static_cast<size_t>(f)]
                                   : nullptr;
      if (vf) {
        hz *= std::exp2((n.pitch - 60.0) * static_cast<double>(vf->keytrack) / 12.0);
      } else if (V(&n, filtP(f, F_KeyTrack)) >= 0.5f) {
        hz *= std::exp2((n.pitch - (G(tailP(T_KeyCentre)) >= 0.5f ? 32.0 : 60.0)) / 12.0);
      }
      hz *= std::exp2((n.rndCut + n.vc.cutoff) * 2.0);
      hz = gl::clampSafe(hz, 8.0, srv_ * 0.48);
      const double res = std::clamp(V(&n, filtP(f, F_Res)) + (boost ? 0.f : fy * 0.25f), 0.f, 1.f);
      double spread = filterStereoSpan(V(&n, filtP(f, F_Stereo)));
      if (vitalOn) {
        const int cd = destOf_[static_cast<size_t>(filtP(f, F_Freq))];
        if (cd >= 0) {
          const double dStereo = static_cast<double>(n.offR[cd] - n.off[cd]);
          if (std::fabs(dStereo) > 1e-5) spread += dStereo * 64.0;  // stereo cutoff mod delta in semitones
        }
      }
      Filter& flt = f == 0 ? *n.f1 : *n.f2;
      const PzBank* pz = aux_ ? &aux_->model.pz[static_cast<size_t>(f)] : nullptr;
      if (fOn[f]) {
        if (vf) {
          const double drvDb = std::clamp(static_cast<double>(V(&n, filtP(f, F_Drive))) * 20.0, 0.0, 20.0);
          const double blend = std::clamp(static_cast<double>(vf->blend + n.vOff[7 + f]), 0.0, 2.0);
          const double bt = std::clamp(static_cast<double>(vf->blendTranspose + n.vOff[13 + f]), 0.0, 84.0);
          const double vfx = std::clamp(static_cast<double>(vf->formantX + n.vOff[9 + f]), 0.0, 1.0);
          const double vfy = std::clamp(static_cast<double>(vf->formantY + n.vOff[11 + f]), 0.0, 1.0);
          flt.setVital(vf->model, vf->style, srv_, hz, res, drvDb, blend, bt, vfx, vfy, vf->formantTranspose, vf->formantRes, vf->formantSpread, spread);
        } else {
          flt.set(type, srv_, hz, res, V(&n, filtP(f, F_Drive)), V(&n, filtP(f, F_Var)), spread, boost, G(tailP(T_Pad1 + f)) >= 0.5f, pz, fx, fy);
        }
      }
      fMix[f] = V(&n, filtP(f, F_Wet));
      fLev[f] = static_cast<float>(busGain(V(&n, filtP(f, F_Level))));
      if (&n == lead_) live_.cut[f].store(static_cast<float>(hz), std::memory_order_relaxed);
    }
    c.serial = 0;  // 1: F1 -> F2, 2: F2 -> F1
    if (dest[RtF1] == 0) c.serial = 1;
    else if (dest[RtF2] == 0) c.serial = 2;
    c.amp = ampGain(&n) * n.exprGain;
    if (vitalOn && std::fabs(aux_->model.vital.velocityTrack) > 1e-4f) {
      // Vital: amplitude x lerp(1, velocity, track), squared with the envelope
      const float vt = std::clamp(aux_->model.vital.velocityTrack, -1.f, 1.f);
      const float vm = std::max(0.f, (1.f - vt) + vt * n.vel);
      c.amp *= vm * vm;
    }
    for (int e = 0; e < kEnvs; ++e) {
      c.es[e] = envSet(&n, e);
      envRetime(n.env[e], c.es[e], srv_);
    }
    if (vitalOn) {
      for (int e = 0; e < 2; ++e) {
        c.vitalEs[e] = vitalEnvSet(e);
        envRetime(n.vitalEnv[e], c.vitalEs[e], srv_);
      }
    }
    // multisample own envelope & active FM/RM modulator bitmask per oscillator
    for (int o = 0; o < kOscs; ++o) {
      c.menvOn[o] = V(&n, oscP(o, O_MEnvOn)) >= 0.5f;
      const int a = o == 0 ? 1 : 0, b = o == 2 ? 1 : 2;
      c.os[o].fmActive = static_cast<uint8_t>((c.os[a].on ? 1u : 0u) | (c.os[b].on ? 2u : 0u) | (c.noiseOn ? 4u : 0u) |
                                              (c.subOn ? 8u : 0u) | (c.fOn[0] ? 16u : 0u) | (c.fOn[1] ? 32u : 0u));
      c.os[o].fmTable = static_cast<uint8_t>((c.os[a].type == OscWavetable ? 1u : 0u) | (c.os[b].type == OscWavetable ? 2u : 0u));
    }
  }

  // ---------------------------------------------------------------- one note, one chunk of audio
  void renderNote(Note& n, int frames, bool grid, int period) {
    exprVoice(n.vx, n.id);  // K-99: update per-voice MPE expression state
    n.vx.coef = vxCoefOs_, n.vx.shelfA = vxShelfOs_;  // K-535 (A1): at the voice's oversampled rate
    // GitHub #87: the note's velocity glide is n.vv (its ramp in oversampled samples, applied to
    // g0 below); exprVoice also follows it in n.vx.vel, which would scale the note a second time.
    // n.vx keeps only the pressure and timbre response.
    if (n.vx.vel.on()) {
      n.vx.vel = VoiceVel{};
      n.vx.on = n.vx.lt != 0 || n.vx.bt != 0 || std::fabs(n.vx.lc) > 1e-5f || std::fabs(n.vx.bc) > 1e-5f;
      if (!n.vx.on) n.vx.lc = n.vx.bc = 0, n.vx.g = n.vx.hg = 1;
    }
    if (grid || !n.hasCtl) controlNote(n, period);
    Ctl& c = n.ctl;
    OscSet* os = c.os;
    const float* lev = c.lev;
    const float* pl = c.pl;
    const float* pr = c.pr;
    const bool subOn = c.subOn, noiseOn = c.noiseOn;
    const int subShape = c.subShape;
    const bool subLaw = c.subLaw;
    const double subInc = c.subInc;
    const NoiseSrc* nsrc = c.nsrc;
    const Sample* nfile = c.nfile;
    const double nRate = c.nRate;
    const bool nOne = c.nOne;
    const float nColor = c.nColor;
    const bool nTone = c.nTone;
    const float* nTk = c.nTk;
    const int* dest = c.dest;
    const float* bal2 = c.bal2;
    const float* b1 = c.b1;
    const float* b2 = c.b2;
    const bool* fOn = c.fOn;
    const float* fMix = c.fMix;
    const float* fLev = c.fLev;
    const int serial = c.serial;
    const EnvSet* es = c.es;
    const bool* menvOn = c.menvOn;
    const int vframes = frames * os_;
    float* outs[8] = {vbuf_[0].data(), vbuf_[1].data(), vbuf_[2].data(), vbuf_[3].data(), vbuf_[4].data(), vbuf_[5].data(), vbuf_[6].data(), vbuf_[7].data()};
    const float ampTarget = c.amp;
    const float ampSlew = G(G_NoSmooth) >= 0.5f ? 1.f : 0.01f;  // "Disable Smoothing": gain changes apply at once
    if (n.ampSnap) n.ampPrev = ampTarget, n.ampSnap = false;
    // Envelope 1 shapes the amp; the others run only while a link reads them (or the editor shows
    // them). One that waited catches up, at most 4096 samples a chunk.
    bool envRun[kEnvs];
    for (int e = 0; e < kEnvs; ++e) {
      envRun[e] = e == 0 || viewed_ || (envUsed_ >> e & 1u);
      if (!envRun[e]) {
        n.envLag[e] = std::min(n.envLag[e] + vframes, 1 << 26);  // bounded (no overflow on a note held for hours)
        continue;
      }
      if (n.envLag[e] <= 0) continue;
      int k = std::min(n.envLag[e], 4096);
      for (; k > 0 && n.env[e].stage != 0 && n.env[e].stage != 4; --k) envTick(n.env[e], es[e], srv_, n.held);
      if (n.env[e].stage == 0 || n.env[e].stage == 4) {  // resting: nothing left to catch up
        envTick(n.env[e], es[e], srv_, n.held);
        n.envLag[e] = 0;
      } else {
        n.envLag[e] = std::max(0, n.envLag[e] - 4096);
      }
    }
    const bool vitalOn = aux_ && aux_->model.vital.active;
    const bool sampleBounce = vitalOn && aux_->model.vital.sampleBounce;
    for (int i = 0; i < vframes; ++i) {
      for (int e = 0; e < kEnvs; ++e)
        if (envRun[e]) envTick(n.env[e], es[e], srv_, n.held);
      if (vitalOn)
        for (int e = 0; e < 2; ++e) envTick(n.vitalEnv[e], c.vitalEs[e], srv_, n.held);
      // fm sources: previous sample outputs (K-398: the sub's current sample, measured on PD / FM from the sub)
      float sl[5] = {}, sr[5] = {}, mono[5] = {};
      if (subOn) {
        const float x = n.sub.tick(subShape, subInc, subLaw);
        sl[4] = x * lev[4] * pl[4], sr[4] = x * lev[4] * pr[4];
        n.last[4] = x;
      }
      for (int o = 0; o < kOscs; ++o) {
        float fm[6];
        const int a = o == 0 ? 1 : 0, b = o == 2 ? 1 : 2;
        fm[0] = n.last[a], fm[1] = n.last[b], fm[2] = n.last[3], fm[3] = n.last[4], fm[4] = n.last[5], fm[5] = n.last[6];
        if (!os[o].on) {
          n.last[o] = 0;
          n.lastUniN[o] = 1;
          n.lastUni[o][0] = 0;
          continue;
        }
        n.osc[o].tick(os[o], fm, sl[o], sr[o], mono[o], n.lastUni[a], n.lastUniN[a], n.lastUni[b], n.lastUniN[b]);
        if (os[o].type == OscWavetable && os[o].unison > 1) {
          n.lastUniN[o] = os[o].unison;
          const float* vo = n.osc[o].voiceOut();
          for (int u = 0; u < os[o].unison; ++u) n.lastUni[o][u] = vo[u];
        } else {
          n.lastUniN[o] = 1;
          n.lastUni[o][0] = mono[o];
        }
        if (os[o].silent) {  // outside its zone: a warp source only
          n.last[o] = mono[o];
          sl[o] = sr[o] = 0;
          continue;
        }
        float g = lev[o];
        if (menvOn[o] && (os[o].type == OscSample || (os[o].type == OscMultisample && !os[o].msLaw))) g *= msEnv(n, o, frames);
        sl[o] *= g, sr[o] *= g;
        n.last[o] = mono[o];
      }
      if (noiseOn) {
        float a, b;
        n.noise.tick(nsrc, nfile, nRate, nOne, nColor, a, b, c.nGeiger, c.nGeigerColor, srv_, c.nWhite, c.nLinear, sampleBounce);
        // K-398: FM/PD/RM noise modulation taps the pre-tone-filter noise signal so Color=0 LP doesn't DC-shift FM pitch.
        n.last[3] = (a + b) * 0.5f;
        if (nTone) a = n.noise.tone(0, a, nTk), b = n.noise.tone(1, b, nTk);
        sl[3] = a * lev[3] * pl[3], sr[3] = b * lev[3] * pr[3];
      }
      // acc[0]: through ENV 1, acc[1]: routes that skip it; main L/R, direct L/R, bus 1 L/R, bus 2 L/R
      float f1l = 0, f1r = 0, f2l = 0, f2r = 0;
      float acc[2][8] = {};
      for (int r = 0; r < 5; ++r) {
        const float xl = sl[r], xr = sr[r];
        if (xl == 0 && xr == 0) continue;
        float* a = acc[c.raw[r] ? 1 : 0];
        switch (dest[r]) {
          case RouteFilter: {
            const bool dualFull = vitalOn && ((r < kOscs && aux_->model.vital.osc[static_cast<size_t>(r)].dualFullSend) ||
                                              (r == 3 && aux_->model.vital.sampleDualFull));
            if (dualFull) {
              f1l += xl, f1r += xr, f2l += xl, f2r += xr;
            } else {
              f1l += xl * (1 - bal2[r]), f1r += xr * (1 - bal2[r]), f2l += xl * bal2[r], f2r += xr * bal2[r];
            }
            break;
          }
          case RouteMain: a[0] += xl, a[1] += xr; break;
          case RouteDirect: a[2] += xl, a[3] += xr; break;
          default: break;
        }
        a[4] += xl * b1[r], a[5] += xr * b1[r], a[6] += xl * b2[r], a[7] += xr * b2[r];
      }
      auto runF = [&](int f, float& l, float& r) {
        if (!fOn[f]) return;
        float a = l, b = r;
        Filter& flt = f == 0 ? *n.f1 : *n.f2;
        flt.process(a, b);
        const float dl = flt.dry(0), dr = flt.dry(1);
        l = (dl + (a - dl) * fMix[f]) * fLev[f];
        r = (dr + (b - dr) * fMix[f]) * fLev[f];
      };
      auto sendF = [&](int rt, float l, float r) {
        float* a = acc[c.raw[rt] ? 1 : 0];
        a[4] += l * b1[rt], a[5] += r * b1[rt], a[6] += l * b2[rt], a[7] += r * b2[rt];
      };
      auto routeF = [&](int f, float l, float r) {
        const int rt = f == 0 ? RtF1 : RtF2;
        float* a = acc[c.raw[rt] ? 1 : 0];
        switch (dest[rt]) {
          case 1: a[0] += l, a[1] += r; break;
          case 2: a[2] += l, a[3] += r; break;
          default: break;
        }
        sendF(rt, l, r);
      };
      if (serial == 1) {
        runF(0, f1l, f1r);
        n.last[5] = (f1l + f1r) * 0.5f;
        f2l += f1l, f2r += f1r;
        sendF(RtF1, f1l, f1r);
        runF(1, f2l, f2r);
        n.last[6] = (f2l + f2r) * 0.5f;
        routeF(1, f2l, f2r);
      } else if (serial == 2) {
        runF(1, f2l, f2r);
        n.last[6] = (f2l + f2r) * 0.5f;
        f1l += f2l, f1r += f2r;
        sendF(RtF2, f2l, f2r);
        runF(0, f1l, f1r);
        n.last[5] = (f1l + f1r) * 0.5f;
        routeF(0, f1l, f1r);
      } else {
        runF(0, f1l, f1r);
        runF(1, f2l, f2r);
        n.last[5] = (f1l + f1r) * 0.5f;
        n.last[6] = (f2l + f2r) * 0.5f;
        routeF(0, f1l, f1r);
        routeF(1, f2l, f2r);
      }
      // amp: ENV 1 x amp, steal fade, smoothed per sample
      n.ampPrev += (ampTarget - n.ampPrev) * ampSlew;
      float g0 = n.ampPrev * n.vv.next();  // GitHub #87 (exactly 1 without a velocity glide)
      if (n.stealing) {
        n.fade -= n.fadeStep;
        if (n.fade <= 0) {
          n.fade = 0;
          n.active = false;
        }
        g0 *= std::max(0.f, n.fade);
      }
      // Vital squares its voice amplitude (envelope 1 x velocity), so the level follows env^2
      const float e0 = static_cast<float>(n.env[0].level);
      const float g = (vitalOn ? e0 * e0 : e0) * g0;
      if (n.vx.on) {
        float mL = acc[0][0] * g + acc[1][0] * g0;
        float mR = acc[0][1] * g + acc[1][1] * g0;
        n.vx.apply(mL, mR);
        outs[0][i] += mL;
        outs[1][i] += mR;
        for (int k = 2; k < 8; ++k) outs[k][i] += (acc[0][k] * g + acc[1][k] * g0) * n.vx.g;
      } else {
        for (int k = 0; k < 8; ++k) outs[k][i] += acc[0][k] * g + acc[1][k] * g0;
      }
    }
    // a non-finite value (extreme settings) must not stay in the note's state
    float chk = 0;
    for (float v : n.last) chk += v;
    if (!std::isfinite(chk)) {
      n.f1->reset();
      n.f2->reset();
      for (float& v : n.last) v = 0;
    }
    // end of the note: ENV 1 finished, unless an oscillator bypassing ENV 1 still has its own finite release/sample tail
    bool rawTail = false;
    if (!n.held && n.env[0].stage == 0) {
      for (int o = 0; o < kOscs; ++o) {
        if (!os[o].on || os[o].silent) continue;
        const bool skipsEnv1 = c.raw[o] || (dest[o] == RouteFilter && ((bal2[o] < 1.f && c.raw[5]) || (bal2[o] > 0.f && c.raw[6])));
        if (!skipsEnv1) continue;
        if (os[o].type == OscMultisample && os[o].msLaw && !n.osc[o].finished()) rawTail = true;
        else if (os[o].type == OscSample && (os[o].loopMode == 0 || os[o].loopMode == 4) && !n.osc[o].finished()) rawTail = true;
        else if (menvOn[o] && (os[o].type == OscSample || (os[o].type == OscMultisample && !os[o].msLaw)) && n.menv[o] > 1e-4f) rawTail = true;
      }
    }
    if (!n.held && n.env[0].stage == 0 && !rawTail) n.active = false;
    if (n.active && n.env[0].stage == 0 && n.env[0].level <= 0 && !n.held && !rawTail) n.active = false;
    if (!n.active)
      for (int o = 0; o < kOscs; ++o)
        if (static_cast<int>(G(oscP(o, O_PhaseMemory))) > 0) n.osc[o].savePhases(phaseMem_[o]);
    if (!n.active) subPhase_ = n.sub.ph;
  }
  float msEnv(Note& n, int o, int frames) {
    // multisample / sample own envelope (D A H D S R), advanced per sample at the voice rate
    (void)frames;
    const double srv = srv_;
    float& lv = n.menv[o];
    int& st = n.menvStage[o];
    const double tD = envTime(V(&n, oscP(o, O_MDelay))), tA = envTime(V(&n, oscP(o, O_MAttack))), tH = envTime(V(&n, oscP(o, O_MHold)));
    const double tDe = envTime(V(&n, oscP(o, O_MDecay))), sus = levelGain(V(&n, oscP(o, O_MSustain))), tR = envTime(V(&n, oscP(o, O_MRelease)));
    double& tt = n.menvT[o];
    if (!n.held && st < 6) st = 6;
    switch (st) {
      case 1:  // delay
        lv = 0;
        tt += 1.0 / srv;
        if (tt >= tD) st = 2, tt = 0;
        break;
      case 2: lv += static_cast<float>(1.0 / std::max(1.0, tA * srv)); if (lv >= 1) lv = 1, st = 3, tt = 0; break;
      case 3:  // hold
        tt += 1.0 / srv;
        if (tt >= tH) st = 4;
        break;
      case 4: lv -= static_cast<float>((1.0 - sus) / std::max(1.0, tDe * srv)); if (lv <= sus) lv = static_cast<float>(sus), st = 5; break;
      case 5: lv = static_cast<float>(sus); break;
      default: lv -= static_cast<float>(std::max(1e-6, static_cast<double>(lv)) / std::max(1.0, tR * srv) * 4.0); if (lv < 0) lv = 0; break;
    }
    return lv;
  }

  // ---------------------------------------------------------------- sequencers
  void runSequencers(int m) {
    const bool arpOn = G(G_ArpOn) >= 0.5f, clipOn = G(G_ClipOn) >= 0.5f;
    if (!aux_ || (!arpOn && !clipOn)) {
      if (arpWas_) arp_.allOff(), flushSeq(seqOut_);
      arpWas_ = false;
      return;
    }
    arpWas_ = true;
    seqOut_.n = 0;
    const int midiOut = static_cast<int>(G(G_MidiOut));
    if (clipOn) {
      float offs[3] = {GV(G_ClipTranspose), GV(G_ClipRate), GV(G_ClipOffset)};
      clipSeq_.n = 0;
      // clip lanes: automation values override their target parameters
      auto lanes = [&](const ClipSlot& c) {
        for (int l = 0; l < std::min(32, static_cast<int>(c.lanes.size())); ++l) {
          const int t = c.lanes[static_cast<size_t>(l)].target;
          if (t >= 0 && t < kParamCount && laneVal_[l] >= 0) base_[static_cast<size_t>(t)] = fromNorm(pmaps()[static_cast<size_t>(t)], laneVal_[l]);
        }
      };
      const uint32_t run = aux_->model.clipRun & ((1u << kClipSlots) - 1);
      if (run != runMask_) {  // launched clips changed: restart them on the song position
        for (int s = 0; s < kClipSlots; ++s) {
          runClip_[static_cast<size_t>(s)].stop(clipSeq_);
          if (run & (1u << s)) runClip_[static_cast<size_t>(s)].startSong();
        }
        runMask_ = run;
      }
      if (run) {
        for (int s = 0; s < kClipSlots; ++s)
          if (run & (1u << s)) {
            const ClipSlot& c = aux_->model.clip[static_cast<size_t>(s)];
            std::fill_n(laneVal_, 32, -1.f);
            runClip_[static_cast<size_t>(s)].run(c, offs, m, sr_, tempo_, beat_, playing_, G(G_Swing), static_cast<int>(G(G_SwingDiv)), clipSeq_, laneVal_, 32, s);
            lanes(c);
          }
      }
      if (!run || aux_->model.clipSpan >= 0) {
        const int sc = spanClipIdx();
        const ClipSlot& c = aux_->model.clip[static_cast<size_t>(sc)];
        std::fill_n(laneVal_, 32, -1.f);
        clip_.run(c, offs, m, sr_, tempo_, beat_, playing_, G(G_Swing), static_cast<int>(G(G_SwingDiv)), clipSeq_, laneVal_, 32, sc);
        lanes(c);
        for (auto& sp : spanClip_)
          if (sp.active() || sp.held() > 0) sp.run(c, offs, m, sr_, tempo_, beat_, playing_, G(G_Swing), static_cast<int>(G(G_SwingDiv)), clipSeq_, laneVal_, 0, sc);
      }
      for (int i = 0; i < clipSeq_.n; ++i) {
        const SeqNote& e = clipSeq_.ev[i];
        if (midiOut == 1 || midiOut == 2) midi(e);  // Clip Player, Synth
        if (arpOn && inArpZone(e.key)) {
          if (e.on) arp_.noteOn(e.key, e.vel);
          else arp_.noteOff(e.key);
        } else {
          seqOut_.push(e);
        }
      }
      live_.clipPos.store(clip_.position(), std::memory_order_relaxed);
    }
    if (arpOn) {
      const ArpSlot& s = aux_->model.arp[static_cast<size_t>(activeArp())];
      float offs[14];
      for (int i = 0; i < 14; ++i) offs[i] = GV(G_ArpRate + i);
      // K-477 H5: the key here (the song's, else Key + Scale) and a change inside this period from its sample
      const std::vector<int>* scA = &ownScale_;
      const std::vector<int>* scB = nullptr;
      int keyA = static_cast<int>(G(G_Key)), keyB = keyA, changeAt = 1 << 30;
      if (followSong_) {
        const double tick = beat_ * ppq_;
        const HarmonySpan* sp = harmonySpanAt(harmony_, harmonyCount_, tick);
        if (sp && sp->hasKey()) keySteps(*sp, songScaleA_), scA = &songScaleA_, keyA = sp->keyRoot + 1;
        double next = -1;
        if (sp) next = static_cast<double>(sp->end);
        else
          for (int k = 0; k < harmonyCount_ && next < 0; ++k)
            if (static_cast<double>(harmony_[k].start) > tick) next = static_cast<double>(harmony_[k].start);
        const double at = next >= 0 ? (next - tick) / ppq_ * 60.0 / tempo_ * sr_ : 1e18;
        if (at < m) {
          const HarmonySpan* nx = harmonySpanAt(harmony_, harmonyCount_, next);
          changeAt = std::max(0, static_cast<int>(std::ceil(at - 1e-9)));
          if (nx && nx->hasKey()) keySteps(*nx, songScaleB_), scB = &songScaleB_, keyB = nx->keyRoot + 1;
          else scB = &ownScale_, keyB = static_cast<int>(G(G_Key));
        }
      }
      arp_.run(s, offs, m, sr_, tempo_, beat_, playing_, G(G_Swing), static_cast<int>(G(G_SwingDiv)), *scA, keyA, seqOut_, scB, keyB, changeAt);
      live_.arpStep.store(arp_.step(), std::memory_order_relaxed);
      if (midiOut == 2 || midiOut == 3)  // Synth, Arpeggiator (K-438: its notes only)
        for (int i = 0; i < seqOut_.n; ++i) midi(seqOut_.ev[i]);
    }
    flushSeq(seqOut_);
  }
  void midi(const SeqNote& e) {
    if (midiCount_ >= 256) return;
    midiOut_[midiCount_++] = {e.offset, static_cast<uint8_t>(e.on ? 0x90 : 0x80), static_cast<uint8_t>(e.key), static_cast<uint8_t>(e.on ? std::clamp(static_cast<int>(e.vel * 127), 1, 127) : 0)};
  }
  void flushSeq(SeqOut& o) {
    for (int i = 0; i < o.n; ++i) {
      const SeqNote& e = o.ev[i];
      const uint32_t id = 0xA0000000u | static_cast<uint32_t>(e.key);
      if (e.on) playNote(id, e.key, e.vel, NoteProps{}, e.clipSlot, e.clipNote);
      else stopNote(id);
    }
    o.n = 0;
  }

  // ---------------------------------------------------------------- chunk
  void renderChunk(float* L, float* R, int m, bool grid, int period) {
    const int vframes = m * os_;
    for (auto& b : vbuf_) std::fill(b.begin(), b.begin() + vframes, 0.f);
    // global LFOs (mono LFOs, free-running phases, the global matrix context): on the control grid
    const double dt = period / sr_;
    if (grid)
      for (int l = 0; l < kLfos; ++l) {
        // free-running phases are read by notes that start (and mono LFOs by the matrix): an LFO
        // nothing links to only keeps its clock
        if (viewed_ || (lfoUsed_ >> l & 1u)) {
          lfoCatchUp(nullptr, globalLfo_[l], l, globalLag_[l], dt, true, true);
          stepLfo(nullptr, globalLfo_[l], l, dt, true, true);
        } else {
          globalLag_[l] += dt;
        }
      }
    // lead note: newest sounding note
    lead_ = nullptr;
    for (auto& n : notes_)
      if (n.active && !n.stealing && (!lead_ || n.age > lead_->age)) lead_ = &n;
    for (auto& n : notes_)
      if (n.active) renderNote(n, m, grid, period);
    if (grid) {
      if (lead_ && lead_->active) {
        for (int d = 0; d < destCount_; ++d) goff_[d] = lead_->off[d];
        for (int l = 0; l < kLfos; ++l) {
          lastPolyLfo_[l] = static_cast<float>(lead_->lfo[l].out);
          lastPolyLfoY_[l] = static_cast<float>(lead_->lfo[l].y);
        }
      } else {
        evalMatrix(nullptr, goff_, static_cast<float>(dt));
      }
    }
    if (lead_ && !lead_->active) lead_ = nullptr;
    // decimate the voice buses to the base rate
    float bus[8][kCtl];
    for (int c = 0; c < 8; ++c) {
      const float* src = vbuf_[static_cast<size_t>(c)].data();
      // an unused bus (no send, nothing direct): silence in, a silent filter, silence out
      if (lawDec_) {
        if (decimAp_[c].quiet() && std::all_of(src, src + vframes, [](float v) { return v == 0.f; })) {
          decimAp_[c].reset();  // the all-pass state rings on: clear it rather than keep a stale tail
          decimAp_[c].zrun = 128;
          std::fill(bus[c], bus[c] + m, 0.f);
          continue;
        }
        for (int i = 0; i < m; ++i) bus[c][i] = decimAp_[c].push2(src[2 * i], src[2 * i + 1]);
        continue;
      }
      if (os_ > 1 && decim_[c].quiet() && (os_ == 2 || decim_[8 + c].quiet()) && std::all_of(src, src + vframes, [](float v) { return v == 0.f; })) {
        std::fill(bus[c], bus[c] + m, 0.f);
        continue;
      }
      if (os_ == 1) {
        std::copy(src, src + m, bus[c]);
      } else if (os_ == 2) {
        for (int i = 0; i < m; ++i) bus[c][i] = decim_[c].push2(src[2 * i], src[2 * i + 1]);
      } else {
        for (int i = 0; i < m; ++i) {
          const float a = decim_[8 + c].push2(src[4 * i], src[4 * i + 1]);
          const float b = decim_[8 + c].push2(src[4 * i + 2], src[4 * i + 3]);
          bus[c][i] = decim_[c].push2(a, b);
        }
      }
    }
    if (gFxInputHook) {
      float* const bp[8] = {bus[0], bus[1], bus[2], bus[3], bus[4], bus[5], bus[6], bus[7]};
      gFxInputHook(bp, m);
    }
    // effect racks
    FxContext fc;
    fc.sr = sr_, fc.tempo = tempo_, fc.beat = beat_, fc.playing = playing_, fc.driveBoost = G(tailP(T_DriveMode)) >= 0.5f;
    fc.noteRetrig = fxRetrig_;
    fc.imported = modLaw_;
    fxRetrig_ = false;
    // bus / direct / master gains: under the imported law they glide to their targets over about
    // 113 ms and snap within 0.01, as the source's gain smoothing does
    const bool gliding = stepGains(m, true);  // per-sample gains for this chunk (bus 1, bus 2, direct, master)
    const std::array<float, 4> g0{gainNow_[0], gainNow_[1], gainNow_[2], gainNow_[3]};
    auto gain = [&](int k, int i) { return gliding ? gainRamp_[k][i] : g0[static_cast<size_t>(k)]; };
    // bus chain: one bus feeds the other's input (after its own rack and level) instead of going to
    // its own output; one direction only, so there is no feedback. Both ways: bus 2 feeds bus 1 and
    // bus 1's return is dropped (as the source plays it)
    const int chain = static_cast<int>(std::lround(G(tailP(T_BusChain))));
    if (chain >= 2) {
      runRack(2, bus[6], bus[7], m, fc);
      for (int i = 0; i < m; ++i) bus[4][i] += bus[6][i] * gain(1, i), bus[5][i] += bus[7][i] * gain(1, i);
      runRack(1, bus[4], bus[5], m, fc);
    } else {
      runRack(1, bus[4], bus[5], m, fc);
      if (chain == 1)
        for (int i = 0; i < m; ++i) bus[6][i] += bus[4][i] * gain(0, i), bus[7][i] += bus[5][i] * gain(0, i);
      runRack(2, bus[6], bus[7], m, fc);
    }
    for (int i = 0; i < m; ++i) {
      if (chain == 0 || chain == 2) {
        const int o = G(G_Bus1Dest) < 0.5f ? 0 : 2;
        bus[o][i] += bus[4][i] * gain(0, i), bus[o + 1][i] += bus[5][i] * gain(0, i);
      }
      if (chain <= 1) {
        const int o = G(G_Bus2Dest) < 0.5f ? 0 : 2;
        bus[o][i] += bus[6][i] * gain(1, i), bus[o + 1][i] += bus[7][i] * gain(1, i);
      }
    }
    runRack(0, bus[0], bus[1], m, fc);
    float pk = 0;
    const float lim = modLaw_ ? 4.f : 1e30f;  // imported: the output is held within +-4 (+12 dBFS)
    for (int i = 0; i < m; ++i) {
      const float dv = gain(2, i), mv = gain(3, i);
      float l = gl::clampSafe((bus[0][i] + bus[2][i] * dv) * mv, -lim, lim);
      float r = gl::clampSafe((bus[1][i] + bus[3][i] * dv) * mv, -lim, lim);
      if (!std::isfinite(l) || !std::isfinite(r)) l = r = 0;
      L[i] += l;
      R[i] += r;
      pk = std::max(pk, std::max(std::fabs(l), std::fabs(r)));
    }
    outPeak_ = std::max(pk, outPeak_ * 0.95f);
    // effect tails keep the instrument alive after the last note
    if (pk > 1e-6f || activeCount() > 0) tailLeft_ = static_cast<int>(sr_ * 0.25);
    else if (tailLeft_ > 0) tailLeft_ = std::max(0, tailLeft_ - m);
    sleepCheck(pk, m);
  }
  // ---------------------------------------------------------------- idle sleep
  // Asleep, a chunk does only what a later note hears: the free-running global LFOs, the global
  // matrix (its smoothing) and the bus / master gain glide, exactly as a running chunk does with
  // no note. Voices, decimators and effect racks are skipped and the output is silence (the racks
  // went quiet for longer than any of their delay lines can hold sound).
  static constexpr float kQuiet = 1e-6f;  // -120 dBFS, as the effect tail that keeps active() on
  bool busy() const {
    for (const auto& n : notes_)
      if (n.active) return true;
    if (runMask_ != 0 && playing_) return true;
    for (const auto& sp : spanClip_)
      if (sp.active()) return true;
    return arp_.held() || clip_.active();
  }
  void wake() {
    asleep_ = false;
    quietFrames_ = 0;
  }
  int holdFrames() const {
    double secs = 0.25;
    for (int s = 0; s < kFxSlots; ++s) {
      const int type = fxType(s);
      if (type == FxNone || G(fxP(s, X_On)) < 0.5f) continue;
      float pv[kFxParams];
      for (int q = 0; q < kFxParams; ++q) pv[q] = fxParam(s, q);
      secs += fxHoldSeconds(bank_ ? bank_->unit[static_cast<size_t>(s)].get() : nullptr, type, pv, tempo_);
    }
    return static_cast<int>(secs * sr_);
  }
  // after a running chunk with output peak pk: count the quiet, and sleep once it held long enough
  void sleepCheck(float pk, int m) {
    if (pk > kQuiet || busy() || !sleepAllowed_ || offline_) {
      quietFrames_ = 0;
      return;
    }
    if (quietFrames_ == 0) holdFrames_ = holdFrames();
    quietFrames_ += m;
    if (quietFrames_ >= holdFrames_) {
      asleep_ = true;
      tailLeft_ = 0;
      outPeak_ = 0;
    }
  }
  void idleChunk(int m, bool grid, int period) {
    const double dt = period / sr_;
    lead_ = nullptr;
    if (grid) {
      // an LFO no matrix slot reads makes no sound: asleep it runs only for the editor
      for (int l = 0; l < kLfos; ++l)
        if (viewed_ || (lfoUsed_ >> l & 1u)) {
          lfoCatchUp(nullptr, globalLfo_[l], l, globalLag_[l], dt, true, true);
          stepLfo(nullptr, globalLfo_[l], l, dt, true, true);
        } else {
          globalLag_[l] += dt;
        }
      evalMatrix(nullptr, goff_, static_cast<float>(dt));
    }
    stepGains(m, false);
  }
  // the bus 1 / bus 2 / direct / master gains for this chunk; ramp: write the per-sample gains
  // (gainRamp_). Returns true when they glide within the chunk.
  bool stepGains(int m, bool ramp) {
    const float tgt[4] = {static_cast<float>(busGain(GV(G_Bus1Vol))), static_cast<float>(busGain(GV(G_Bus2Vol))),
                          static_cast<float>(busGain(GV(G_DirectVol))), static_cast<float>(masterGain(GV(G_MasterVol)))};
    const bool glide = modLaw_ && gainsSet_;
    if (!glide)
      for (int k = 0; k < 4; ++k) gainNow_[k] = tgt[k];
    gainsSet_ = true;
    const bool gliding = glide && (gainNow_[0] != tgt[0] || gainNow_[1] != tgt[1] || gainNow_[2] != tgt[2] || gainNow_[3] != tgt[3]);
    if (!gliding) return false;
    const float gk = static_cast<float>(1.0 - std::exp(-1.0 / (0.1134 * sr_)));
    for (int i = 0; i < m; ++i)
      for (int k = 0; k < 4; ++k) {
        gainNow_[k] += (tgt[k] - gainNow_[k]) * gk;
        if (std::fabs(tgt[k] - gainNow_[k]) < 0.01f) gainNow_[k] = tgt[k];
        if (ramp) gainRamp_[static_cast<size_t>(k)][static_cast<size_t>(i)] = gainNow_[k];
      }
    return true;
  }
  float fxParam(int slot, int p) const { return std::clamp(GV(fxP(slot, X_P0 + p)), 0.f, 1.f); }
  int fxType(int slot) const { return std::clamp(static_cast<int>(std::lround(G(fxP(slot, X_Type)))), 0, FxTypeCount - 1); }
  void runRack(int rack, float* L, float* R, int m, const FxContext& fc) {
    if (!bank_) return;
    for (const auto& node : aux_->fx.empty() ? fxOrder_ : aux_->fx) (void)node;
    const std::vector<FxNode>& order = rackOrder();
    for (size_t i = 0; i < order.size(); ++i) {
      const FxNode& nd = order[i];
      if (nd.rack != rack || nd.parent >= 0) continue;
      runNode(nd, order, L, R, m, fc);
    }
  }
  const std::vector<FxNode>& rackOrder() {
    // resolved order (model order + typed slots not listed)
    fxOrder_.clear();
    std::array<bool, kFxSlots> seen{};
    for (const auto& nd : aux_->model.fx) {
      if (nd.slot < 0 || nd.slot >= kFxSlots || seen[static_cast<size_t>(nd.slot)] || fxType(nd.slot) == FxNone) continue;
      seen[static_cast<size_t>(nd.slot)] = true;
      fxOrder_.push_back(nd);
    }
    for (int s = 0; s < kFxSlots; ++s)
      if (!seen[static_cast<size_t>(s)] && fxType(s) != FxNone) fxOrder_.push_back({s, 0, -1, 0});
    return fxOrder_;
  }
  void runNode(const FxNode& nd, const std::vector<FxNode>& order, float* L, float* R, int m, const FxContext& fc) {
    const int type = fxType(nd.slot);
    if (type == FxNone || G(fxP(nd.slot, X_On)) < 0.5f) return;
    FxUnit* u = bank_->unit[static_cast<size_t>(nd.slot)].get();
    float p[kFxParams];
    for (int q = 0; q < kFxParams; ++q) p[q] = fxParam(nd.slot, q);
    if (type >= FxSplitLH) {
      const int bands = type == FxSplitLMH ? 3 : 2;
      float bl[3][kCtl], br[3][kCtl];
      if (type == FxSplitMS) {
        for (int i = 0; i < m; ++i) {
          bl[0][i] = br[0][i] = (L[i] + R[i]) * 0.5f;
          bl[1][i] = (L[i] - R[i]) * 0.5f, br[1][i] = -bl[1][i];
        }
      } else {
        Lr4& x1 = split_[nd.slot][0];
        Lr4& x2 = split_[nd.slot][1];
        x1.set(sr_, fxPlain(type, 0, p[0]));
        if (bands == 3) x2.set(sr_, std::max(fxPlain(type, 0, p[0]) * 1.2, fxPlain(type, 1, p[1])));
        for (int i = 0; i < m; ++i) {
          double lo, hi, lo2, hi2;
          x1.split(0, L[i], lo, hi);
          x1.split(1, R[i], lo2, hi2);
          bl[0][i] = static_cast<float>(lo), br[0][i] = static_cast<float>(lo2);
          if (bands == 3) {
            double mlo, mhi, mlo2, mhi2;
            x2.split(0, hi, mlo, mhi);
            x2.split(1, hi2, mlo2, mhi2);
            bl[1][i] = static_cast<float>(mlo), br[1][i] = static_cast<float>(mlo2);
            bl[2][i] = static_cast<float>(mhi), br[2][i] = static_cast<float>(mhi2);
          } else {
            bl[1][i] = static_cast<float>(hi), br[1][i] = static_cast<float>(hi2);
          }
        }
      }
      const int byp0 = fxParamIndex(type, "kParamBand1Bypass");
      for (int b = 0; b < bands; ++b) {
        const bool bypass = byp0 >= 0 && fxPlain(type, byp0 + b, p[byp0 + b]) >= 0.5;
        if (bypass) continue;
        for (const auto& c : order)
          if (c.parent == nd.slot && c.band == b && c.rack == nd.rack) runNode(c, order, bl[b], br[b], m, fc);
      }
      for (int i = 0; i < m; ++i) {
        if (type == FxSplitMS) {
          L[i] = bl[0][i] + bl[1][i];
          R[i] = br[0][i] + br[1][i];
        } else {
          L[i] = bl[0][i] + bl[1][i] + (bands == 3 ? bl[2][i] : 0.f);
          R[i] = br[0][i] + br[1][i] + (bands == 3 ? br[2][i] : 0.f);
        }
      }
      if (u) fxProcess(*u, type, p, L, R, m, fc, aux_, nd.slot);  // level
      return;
    }
    if (!u) return;
    fxProcess(*u, type, p, L, R, m, fc, aux_, nd.slot);
  }

  void publishLive() {
    live_.voices.store(activeCount(), std::memory_order_relaxed);
    const Note* n = lead_;
    for (int o = 0; o < kOscs; ++o) {
      live_.oscPos[o].store(n ? static_cast<float>(n->osc[o].displayPos()) : GV(oscP(o, O_WtPos)), std::memory_order_relaxed);
      live_.oscOn[o].store(n ? 1 : 0, std::memory_order_relaxed);
    }
    for (int e = 0; e < kEnvs; ++e) {
      live_.env[e].store(n ? static_cast<float>(n->env[e].level) : 0.f, std::memory_order_relaxed);
      live_.envStage[e].store(n ? n->env[e].stage : 0, std::memory_order_relaxed);
      live_.envTime[e].store(n ? static_cast<float>(n->env[e].secs) : 0.f, std::memory_order_relaxed);
      live_.envProg[e].store(n ? static_cast<float>(std::min(1.0, n->env[e].t)) : 0.f, std::memory_order_relaxed);
    }
    for (int l = 0; l < kLfos; ++l) {
      const bool mono = G(lfoP(l, L_Mono)) >= 0.5f || !n;
      const LfoState& s = mono ? globalLfo_[l] : n->lfo[l];
      live_.lfo[l].store(static_cast<float>(s.out), std::memory_order_relaxed);
      live_.lfoPh[l].store(static_cast<float>(s.phase), std::memory_order_relaxed);
      live_.lfoRd[l].store(static_cast<float>(s.read), std::memory_order_relaxed);
    }
    for (int s = 0; s < kModSlots; ++s) live_.mod[s].store(n ? n->modOut[s] : gmodOut_[s], std::memory_order_relaxed);
    // every source as the matrix sees it for the lead note (the source meters on the tabs);
    // with no note sounding, per-note properties keep the last note's value
    for (int s = SrcNone + 1; s < SourceCount; ++s) {
      if (!n && heldNoteSource(s)) continue;
      live_.src[s].store(sourceValue(n, s), std::memory_order_relaxed);
    }
    if (bank_)
      for (int s = 0; s < kFxSlots; ++s)
        live_.fx[s].store(bank_->unit[static_cast<size_t>(s)] ? fxMeter(*bank_->unit[static_cast<size_t>(s)]) : 0.f, std::memory_order_relaxed);
    live_.outL.store(outPeak_, std::memory_order_relaxed);
  }

  struct HeldKey {
    uint32_t id;
    int key;
    double pitch;
  };

  const Aux* aux_ = nullptr;
  int lastArpActive_ = 0, lastClipActive_ = 0;
  int arpSel_ = -1, clipSel_ = -1;  // slot chosen by the trigger octave (-1: the model's active slot)
  int activeArp() const { return arpSel_ >= 0 ? std::clamp(arpSel_, 0, kArpSlots - 1) : aux_->model.arpActive; }
  int activeClip() const { return clipSel_ >= 0 ? std::clamp(clipSel_, 0, kClipSlots - 1) : aux_->model.clipActive; }
  int spanClipIdx() const { return (aux_ && aux_->model.clipSpan >= 0) ? aux_->model.clipSpan : activeClip(); }
  bool inArpZone(int key) const { return !aux_ || (key >= aux_->model.arpKeyMin && key <= aux_->model.arpKeyMax); }
  std::shared_ptr<const Aux> hostAux_;
  double sr_ = 48000, srv_ = 96000, tempo_ = 120, beat_ = 0;
  float vxCoefOs_ = 0.0f, vxShelfOs_ = 0.0f;  // K-535 (A1): the per-note expression response at srv_
  bool playing_ = false;
  int os_ = 2, prevOs_ = 2;
  std::vector<float> base_;
  std::vector<int> destOf_;
  int destParam_[kModSlots] = {};
  std::array<uint8_t, kModSlots> cubeDest_ = {};  // imported knob law per destination: 0 plain, 1 cube, 2 makeup square
  Note* takeover_ = nullptr;                      // the voice the current note-on steals (taken over in place)
  bool modLaw_ = false;  // T_ModLaw Imported
  Slot slots_[kModSlots];
  int slotCount_ = 0, destCount_ = 0;
  bool audioSrc_ = false;
  uint32_t retrigUsed_ = 0;
  float goff_[kModSlots];
  float gslew_[kModSlots] = {};
  float gmodOut_[kModSlots] = {};
  std::array<Note, kVoices> notes_;
  Note* lead_ = nullptr;
  LfoState globalLfo_[kLfos];
  float lastPolyLfo_[kLfos] = {};
  float lastPolyLfoY_[kLfos] = {};
  std::array<std::vector<float>, 8> vbuf_;
  Decim decim_[16];
  DecimAp decimAp_[8];
  bool lawDec_ = false;
  std::vector<HeldKey> held_ = std::vector<HeldKey>(0);
  std::array<std::pair<uint32_t, int>, 128> idKeys_{};
  int heldExternal_ = 0;
  double recClock_ = 0;
  std::array<std::pair<uint32_t, int>, 32> recIds_{};  // recorded notes held (id, key)
  double lastPitch_ = -1;
  uint64_t ageCounter_ = 0;
  uint32_t rng_ = 0x2468ACEu;
  bool alt_ = false;
  int alt2_ = 0, vcStep_ = -1;
  double phaseMem_[kOscs][kMaxUnison] = {};
  bool memSeeded_[kOscs] = {};
  double subPhase_ = 0;
  float wheel_ = 0, modWheel_ = 0, lastGModWheel_ = 0, pressure_ = 0;
  bool hasModWheel_ = false;
  float chanBend_[16] = {}, chanY_[16] = {}, chanZ_[16] = {};
  bool sustain_ = false;
  std::vector<int> scaleBuf_;
  // K-477 H5: Key from the song
  std::vector<int> ownScale_, songScaleA_, songScaleB_;
  const HarmonySpan* harmony_ = nullptr;
  int harmonyCount_ = 0, ppq_ = 96;
  bool followSong_ = false;
  // The song key's steps from its root (as scaleSteps), no allocation (reserved).
  static void keySteps(const HarmonySpan& sp, std::vector<int>& out) {
    out.clear();
    for (int k = 0; k < 12; ++k)
      if ((sp.keyMask >> ((sp.keyRoot + k) % 12)) & 1u) out.push_back(k);
  }
  Arp arp_;
  ClipPlayer clip_;
  std::array<ClipPlayer, 8> spanClip_;          // poly keyboard span: one player per held key
  size_t spanNext_ = 0;
  std::array<ClipPlayer, kClipSlots> runClip_;  // launched clips following the song (Model::clipRun)
  uint32_t runMask_ = 0;
  bool arpWas_ = false;
  SeqOut seqOut_, clipSeq_;
  float laneVal_[32] = {};
  MidiOutEvent midiOut_[256];
  int midiCount_ = 0;
  // effects
  FxBank* bank_ = nullptr;
  FxBank* parkedBank_ = nullptr;
  std::atomic<FxBank*> pending_;
  std::array<std::atomic<FxBank*>, 4> retired_;
  std::string bankSig_;
  std::vector<FxNode> fxOrder_ = std::vector<FxNode>(0);
  Lr4 split_[kFxSlots][2];
  int tailLeft_ = 0, ctlLeft_ = 0;
  bool asleep_ = false, sleepAllowed_ = true, offline_ = false, matrixBuilt_ = false;
  bool viewed_ = false, publishedAsleep_ = false;
  uint32_t seenViews_ = 0, lfoUsed_ = 0, envUsed_ = 0;  // envUsed_: envelopes a matrix slot reads
  double globalLag_[kLfos] = {};  // the free-running LFOs' waiting clocks (see lfoCatchUp)
  int viewLeft_ = 0;
  int quietFrames_ = 0, holdFrames_ = 0;
  std::vector<float> lastParams_ = std::vector<float>(kParamCount, 0.f);  // the parameters the matrix was built from
  size_t lastN_ = 0;
  const Aux* lastAux_ = nullptr;
  float outPeak_ = 0;
  float gainNow_[4] = {};  // gliding bus 1, bus 2, direct and master gains
  bool gainsSet_ = false;
  bool fxRetrig_ = false;
  std::array<std::vector<float>, 4> gainRamp_;
  Live live_;
};

}  // namespace

// ================================================================== entry points
bool liveView(const Generator* g, LiveView& out) {
  const auto* p = dynamic_cast<const PlasmaGen*>(g);
  if (!p) return false;
  const auto& l = p->live();
  l.views.fetch_add(1, std::memory_order_relaxed);
  out.voices = l.voices.load(std::memory_order_relaxed);
  for (int o = 0; o < kOscs; ++o) out.oscPos[o] = l.oscPos[o].load(std::memory_order_relaxed), out.oscOn[o] = l.oscOn[o].load(std::memory_order_relaxed) != 0;
  for (int e = 0; e < kEnvs; ++e) {
    out.env[e] = l.env[e].load(std::memory_order_relaxed);
    out.envStage[e] = l.envStage[e].load(std::memory_order_relaxed);
    out.envTime[e] = l.envTime[e].load(std::memory_order_relaxed);
    out.envProgress[e] = l.envProg[e].load(std::memory_order_relaxed);
  }
  for (int i = 0; i < kLfos; ++i) out.lfo[i] = l.lfo[i].load(std::memory_order_relaxed), out.lfoPhase[i] = l.lfoPh[i].load(std::memory_order_relaxed), out.lfoRead[i] = l.lfoRd[i].load(std::memory_order_relaxed);
  for (int s = 0; s < kFxSlots; ++s) out.fxMeter[s] = l.fx[s].load(std::memory_order_relaxed);
  for (int s = 0; s < kModSlots; ++s) out.mod[s] = l.mod[s].load(std::memory_order_relaxed);
  for (int f = 0; f < kFilters; ++f) out.filterCut[f] = l.cut[f].load(std::memory_order_relaxed);
  out.outL = out.outR = l.outL.load(std::memory_order_relaxed);
  out.arpStep = l.arpStep.load(std::memory_order_relaxed);
  out.clipPos = l.clipPos.load(std::memory_order_relaxed);
  for (int s = 0; s < SourceCount; ++s) out.source[s] = l.src[s].load(std::memory_order_relaxed);
  return true;
}

float sourceMeterValue(int src, float raw, bool& bipolar) {
  if (!std::isfinite(raw)) raw = 0;
  // already signed: pitch bend and the audio-rate sources
  if (src == SrcPitchBend || (src >= SrcNoise && src <= SrcSub) || src == SrcFilter1 || src == SrcFilter2) {
    bipolar = true;
    return std::clamp(raw, -1.f, 1.f);
  }
  // 0..1 outputs that swing around the middle: LFOs (X and Y), the voice spread, MPE X
  if ((src >= SrcLfo1 && src <= SrcLfo10Y) || src == SrcVoiceMod1 || src == SrcVoiceMod2 || src == SrcExprX) {
    bipolar = true;
    return std::clamp(raw * 2.f - 1.f, -1.f, 1.f);
  }
  bipolar = false;
  return std::clamp(raw, 0.f, 1.f);
}

bool asleep(const Generator* g) {
  const auto* p = dynamic_cast<const PlasmaGen*>(g);
  return p && p->sleeping();
}
void setSleepAllowed(Generator* g, bool allowed) {
  if (auto* p = dynamic_cast<PlasmaGen*>(g)) p->allowSleep(allowed);
}
void previewNote(Generator* g, int key, bool on) {
  auto* p = dynamic_cast<PlasmaGen*>(g);
  if (!p) return;
  if (on) p->previewKey_.store(std::clamp(key, 0, 127));
  else p->previewOff_.store(std::clamp(key, 0, 127));
}

void setClipRecording(Generator* g, bool on) {
  if (auto* p = dynamic_cast<PlasmaGen*>(g)) p->recording_.store(on, std::memory_order_relaxed);
}

int recordedEvents(const Generator* g, uint32_t& readIndex, RecordedEvent* out, int max) {
  const auto* p = dynamic_cast<const PlasmaGen*>(g);
  if (!p) return 0;
  const uint32_t w = p->recWrite_.load(std::memory_order_acquire);
  if (w - readIndex > PlasmaGen::kRecRing) readIndex = w - PlasmaGen::kRecRing;  // overrun: keep the newest
  int n = 0;
  while (readIndex != w && n < max) out[n++] = p->recRing_[readIndex++ % PlasmaGen::kRecRing];
  return n;
}

std::unique_ptr<Generator> createGenerator(const std::string& type) {
  if (type != kType) return nullptr;
  (void)pmaps();
  return std::make_unique<PlasmaGen>();
}

std::unique_ptr<Effect> createEffect(const std::string&) { return nullptr; }

bool prepareAux(const PluginState& state, ChannelAux& aux) {
  if (state.type != kType) return false;
  aux.samples.clear();
  aux.custom = buildAux(state);
  return true;
}

}  // namespace gl::packs::plasma
