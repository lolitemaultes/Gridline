// Gridline — "plasma" pack: clean-room Vital (.vital, .vitalbank, .vitaltable,
// .vitallfo) parser, wavetable keyframe synthesizer, parameter mapper, and
// cross-platform default Vital folder discovery (K-427).
//
// 100% original clean-room implementation written solely from format schema
// specifications; zero third-party code, art, or presets.
#include "plasma_vital.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include "../../core/Platform.h"
#include "../../core/PluginInfo.h"
#include "../../core/Zip.h"
#include "plasma_dsp.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::plasma {

namespace fs = std::filesystem;

// ------------------------------------------------------------------ shared math
double vitalPowerScale(double t, double power) {
  t = std::clamp(t, 0.0, 1.0);
  if (!std::isfinite(power) || std::fabs(power) < 1e-5) return t;
  const double p = std::clamp(power, -20.0, 20.0);
  return std::expm1(p * t) / std::expm1(p);
}

void decodeVitalFxOrder(double code, int order[9]) {
  int rem = std::clamp(static_cast<int>(std::llround(std::isfinite(code) ? code : 0.0)), 0, 362879);
  int avail[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
  int fact = 40320;  // 8!
  for (int i = 0; i < 9; ++i) {
    const int n = 9 - i;
    const int idx = rem / fact;
    rem %= fact;
    order[i] = avail[idx];
    for (int j = idx; j < n - 1; ++j) avail[j] = avail[j + 1];
    if (n > 1) fact /= (n - 1);
  }
}

namespace {

constexpr double kPi = 3.14159265358979323846;

std::string lowerStr(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

double midiToHz(double midi) { return 8.175798915643707 * std::exp2(midi / 12.0); }

double jnum(const Json& o, const char* k, double def) {
  const Json* v = o.find(k);
  if (!v) return def;
  if (v->is(Json::Type::Number) && std::isfinite(v->number)) return v->number;
  if (v->is(Json::Type::Bool)) return v->boolean ? 1.0 : 0.0;
  return def;
}

double jnumStr(const Json& o, const std::string& k, double def) { return jnum(o, k.c_str(), def); }

bool jbool(const Json& o, const char* k, bool def) {
  const Json* v = o.find(k);
  if (!v) return def;
  if (v->is(Json::Type::Bool)) return v->boolean;
  if (v->is(Json::Type::Number) && std::isfinite(v->number)) return v->number >= 0.5;
  return def;
}

std::vector<uint8_t> decodeBase64(const std::string& s, size_t maxBytes = size_t(64) << 20) {
  static const int8_t kDec[256] = {
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63, 52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
      -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14, 15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
      -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40, 41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
      -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1, -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1};
  std::vector<uint8_t> out;
  out.reserve(std::min(maxBytes, (s.size() / 4) * 3 + 4));
  uint32_t acc = 0;
  int bits = 0;
  for (unsigned char c : s) {
    if (c == '=') break;
    const int v = kDec[c];
    if (v < 0) continue;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (out.size() >= maxBytes) break;
      out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
    }
  }
  return out;
}

uint16_t rdU16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t rdU32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// Decodes a RIFF/WAVE blob (PCM 8/16/24/32 or IEEE float32) into mono float samples.
bool decodeWavBytes(const std::vector<uint8_t>& raw, std::vector<float>& mono, int& sampleRate) {
  mono.clear();
  if (raw.size() < 44 || std::memcmp(raw.data(), "RIFF", 4) != 0 || std::memcmp(raw.data() + 8, "WAVE", 4) != 0) return false;
  uint16_t tag = 0, chans = 0, bits = 0;
  sampleRate = 44100;
  size_t off = 12;
  const uint8_t* dataPtr = nullptr;
  uint32_t dataBytes = 0;
  while (off + 8 <= raw.size()) {
    const uint32_t sz = rdU32(raw.data() + off + 4);
    const size_t body = off + 8;
    if (body > raw.size()) break;
    const size_t avail = std::min<size_t>(sz, raw.size() - body);
    if (std::memcmp(raw.data() + off, "fmt ", 4) == 0 && avail >= 16) {
      tag = rdU16(raw.data() + body);
      chans = rdU16(raw.data() + body + 2);
      sampleRate = static_cast<int>(std::clamp<uint32_t>(rdU32(raw.data() + body + 4), 1000u, 384000u));
      bits = rdU16(raw.data() + body + 14);
      if (tag == 0xFFFE && avail >= 26) tag = rdU16(raw.data() + body + 24);
    } else if (std::memcmp(raw.data() + off, "data", 4) == 0) {
      dataPtr = raw.data() + body;
      dataBytes = static_cast<uint32_t>(avail);
      break;
    }
    off = body + sz + (sz & 1u);
  }
  if (!dataPtr || chans < 1 || chans > 8 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) return false;
  const size_t bps = bits / 8;
  const size_t frameBytes = bps * chans;
  if (frameBytes == 0) return false;
  const size_t frames = std::min<size_t>(dataBytes / frameBytes, size_t(4) << 20);
  mono.resize(frames, 0.f);
  for (size_t i = 0; i < frames; ++i) {
    double acc = 0.0;
    for (uint16_t c = 0; c < chans; ++c) {
      const uint8_t* p = dataPtr + i * frameBytes + c * bps;
      double v = 0.0;
      if (tag == 3 && bits == 32) {
        float f = 0.f;
        std::memcpy(&f, p, 4);
        v = std::isfinite(f) ? f : 0.f;
      } else if (bits == 8) {
        v = (static_cast<int>(p[0]) - 128) / 128.0;
      } else if (bits == 16) {
        v = static_cast<int16_t>(rdU16(p)) / 32768.0;
      } else if (bits == 24) {
        int32_t x = static_cast<int32_t>(p[0] | (p[1] << 8) | (p[2] << 16));
        if (x & 0x800000) x |= ~0xFFFFFF;
        v = x / 8388608.0;
      } else if (bits == 32) {
        v = static_cast<int32_t>(rdU32(p)) / 2147483648.0;
      }
      acc += v;
    }
    mono[i] = static_cast<float>(acc / chans);
  }
  return !mono.empty();
}

// Vital tempo index -> beats per cycle. Vital's list: 0 Freeze, 1 = 32/1 (128 beats), 2 = 16/1,
// 3 = 8/1, 4 = 4/1, 5 = 2/1, 6 = 1/1 (4 beats), 7 = 1/2, 8 = 1/4 (1 beat), 9 = 1/8, 10 = 1/16,
// 11 = 1/32, 12 = 1/64 (0.0625 beats). Freeze (0 cycles per beat) returns 0.
double vitalTempoBeats(int idx) {
  static const double kBeats[13] = {0.0, 128.0, 64.0, 32.0, 16.0, 8.0, 4.0, 2.0, 1.0, 0.5, 0.25, 0.125, 0.0625};
  return kBeats[std::clamp(idx, 0, 12)];
}

// Maps a Vital tempo index to Plasma's L_Rate normalized value (index into kLfoDivs, whose
// entries 0..11 are 128, 64, 32 ... 0.0625 beats: Vital index - 1). Freeze maps to the slowest.
float vitalTempoToPlasmaLfoNorm(int idx) {
  const int clamped = std::clamp(idx - 1, 0, 11);
  return static_cast<float>(clamped) / static_cast<float>(std::max(1, lfoRateDivisionCount() - 1));
}

// Vital value scales (how a stored value becomes the value the engine uses).
double vitalQuartic(double v) { return v * v * v * v; }                 // envelope times (seconds)
double vitalExp2(double v) { return std::exp2(v); }                     // "exponential" parameters
// Plasma's output for a Vital patch, relative to Vital's at the same settings (measured on the
// init saw against the installed Vital, see analysis/reports/vital-fidelity)
constexpr double kVitalOutputTrim = 1.0;
constexpr int kMaxVitalMods = 64;  // Vital's modulation connections
double vitalVolumeDb(double raw) { return std::sqrt(std::max(0.0, raw)) - 80.0; }  // volume: sqrt(raw) - 80 dB

int findFilterByName(const char* name) {
  const auto& names = filterNames();
  for (size_t i = 0; i < names.size(); ++i)
    if (names[i] == name) return static_cast<int>(i);
  return 0;
}

// Picks the closest Plasma filter type index for display/fallback when Vital filter is mapped.
int mapVitalFilterType(int model, int style) {
  switch (model) {
    case 0:  // Analog
    case 3:  // Digital
      if (style == 1) return findFilterByName("Low>Band>High 24");
      if (style == 2 || style == 3) return findFilterByName("Low>Notch>High 12");
      if (style == 4) return findFilterByName("Band>Peak>Notch 12");
      return findFilterByName("Low>Band>High 12");
    case 1:  // Dirty
      return findFilterByName("Dirty Ladder");
    case 2:  // Ladder
      return findFilterByName("Ladder");
    case 4:  // Diode
      return findFilterByName("Diode Low");
    case 5:  // Formant
      return findFilterByName("Formant 1");
    case 6:  // Comb
      return (style == 1 || style == 4) ? findFilterByName("Flange +") : (style == 2 || style == 5) ? findFilterByName("Flange -") : findFilterByName("Comb +");
    case 7:  // Phaser
      return style == 1 ? findFilterByName("Phaser 24 -") : findFilterByName("Phaser 24 +");
    default:
      return findFilterByName("Low>Band>High 12");
  }
}

// ------------------------------------------------------------------ wavetable compiler helpers
struct KfScalar {
  double pos = 0.0;
  double val = 0.0;
};

double interpScalar(const std::vector<KfScalar>& kfs, double pos, double def) {
  if (kfs.empty()) return def;
  if (kfs.size() == 1 || pos <= kfs.front().pos) return kfs.front().val;
  if (pos >= kfs.back().pos) return kfs.back().val;
  for (size_t i = 1; i < kfs.size(); ++i) {
    if (pos <= kfs[i].pos) {
      const double span = std::max(1e-9, kfs[i].pos - kfs[i - 1].pos);
      const double t = (pos - kfs[i - 1].pos) / span;
      return kfs[i - 1].val + (kfs[i].val - kfs[i - 1].val) * t;
    }
  }
  return kfs.back().val;
}

double catmullRom(double y0, double y1, double y2, double y3, double t) {
  const double c1 = 0.5 * (y2 - y0);
  const double c2 = y0 - 2.5 * y1 + 2.0 * y2 - 0.5 * y3;
  const double c3 = 0.5 * (y3 - y0) + 1.5 * (y1 - y2);
  return ((c3 * t + c2) * t + c1) * t + y1;
}

float evalWindowShape(int shape, double t) {
  t = std::clamp(t, 0.0, 1.0);
  switch (shape) {
    case 0: return static_cast<float>(0.5 - 0.5 * std::cos(kPi * t));                     // Cos
    case 1: return static_cast<float>(std::sin(0.5 * kPi * t));                           // HalfSin
    case 2: return static_cast<float>(t);                                                 // Linear
    case 3: return t > 0.0 ? 1.f : 0.f;                                                   // Square
    case 4: return static_cast<float>(std::clamp(t - 0.15 * std::sin(2.0 * kPi * t), 0.0, 1.0));  // Wiggle
    default: return static_cast<float>(0.5 - 0.5 * std::cos(kPi * t));
  }
}

void applyWaveWindow(std::array<float, kFrameSize>& fr, int shape, double leftPos, double rightPos) {
  leftPos = std::clamp(leftPos, 0.0, 1.0);
  rightPos = std::clamp(rightPos, 0.0, 1.0);
  for (int i = 0; i < kFrameSize; ++i) {
    const double p = static_cast<double>(i) / static_cast<double>(kFrameSize);
    float w = 1.f;
    if (leftPos > 1e-6 && p < leftPos) w *= evalWindowShape(shape, p / leftPos);
    if (rightPos < 1.0 - 1e-6 && p > rightPos) w *= evalWindowShape(shape, (1.0 - p) / (1.0 - rightPos));
    fr[static_cast<size_t>(i)] *= w;
  }
}

void applyPhaseShift(std::array<float, kFrameSize>& fr, int style, double phaseRad, double mix) {
  mix = std::clamp(mix, 0.0, 1.0);
  if (mix <= 1e-6 && style != 4) return;
  const Fft& fft = fft2048();
  std::array<cpx, kFrameSize> spec{};
  for (int i = 0; i < kFrameSize; ++i) spec[static_cast<size_t>(i)] = cpx(fr[static_cast<size_t>(i)], 0.f);
  fft.forward(spec.data());
  for (int k = 1; k < kFrameSize / 2; ++k) {
    const float mag = std::abs(spec[static_cast<size_t>(k)]);
    float ph = std::arg(spec[static_cast<size_t>(k)]);
    switch (style) {
      case 0: ph += static_cast<float>(phaseRad); break;                                // Normal
      case 1: ph += static_cast<float>((k & 1) ? phaseRad : -phaseRad); break;            // Even/Odd
      case 2: ph += static_cast<float>(phaseRad * k); break;                              // Harmonic
      case 3: ph += static_cast<float>((k & 1) ? phaseRad * k : -phaseRad * k); break;    // Harmonic Even/Odd
      case 4: ph = 0.f; break;                                                            // Clear
      default: ph += static_cast<float>(phaseRad); break;
    }
    const cpx v = std::polar(mag, ph);
    spec[static_cast<size_t>(k)] = v;
    spec[static_cast<size_t>(kFrameSize - k)] = std::conj(v);
  }
  fft.inverse(spec.data());
  const float m = static_cast<float>(mix);
  for (int i = 0; i < kFrameSize; ++i) fr[static_cast<size_t>(i)] += (spec[static_cast<size_t>(i)].real() - fr[static_cast<size_t>(i)]) * m;
}

void applyFreqFilter(std::array<float, kFrameSize>& fr, int style, double cutoff, double shape, bool normalize) {
  const Fft& fft = fft2048();
  std::array<cpx, kFrameSize> spec{};
  for (int i = 0; i < kFrameSize; ++i) spec[static_cast<size_t>(i)] = cpx(fr[static_cast<size_t>(i)], 0.f);
  fft.forward(spec.data());
  const double fc = std::max(0.5, std::exp2(std::clamp(cutoff, 0.0, 10.5)));
  const double slope = 0.25 + std::clamp(shape, 0.0, 1.0) * 6.0;
  for (int k = 1; k < kFrameSize / 2; ++k) {
    const double ratio = static_cast<double>(k) / fc;
    double g = 1.0;
    switch (style) {
      case 0: g = 1.0 / (1.0 + std::pow(ratio, 2.0 * slope)); break;                       // LowPass
      case 1: {                                                                            // BandPass
        const double d = std::log2(std::max(1e-6, ratio)) * slope;
        g = std::exp(-d * d);
        break;
      }
      case 2: g = 1.0 / (1.0 + std::pow(1.0 / std::max(1e-6, ratio), 2.0 * slope)); break; // HighPass
      case 3: g = 0.5 + 0.5 * std::cos(kPi * ratio * (1.0 + shape * 3.0)); break;          // Comb
      case 4: {                                                                            // Notch
        const double d = std::log2(std::max(1e-6, ratio)) * slope;
        g = 1.0 - std::exp(-d * d);
        break;
      }
      default: break;
    }
    const float gf = static_cast<float>(std::clamp(g, 0.0, 1.0));
    spec[static_cast<size_t>(k)] *= gf;
    spec[static_cast<size_t>(kFrameSize - k)] *= gf;
  }
  fft.inverse(spec.data());
  float peak = 0.f;
  for (int i = 0; i < kFrameSize; ++i) {
    fr[static_cast<size_t>(i)] = spec[static_cast<size_t>(i)].real();
    peak = std::max(peak, std::fabs(fr[static_cast<size_t>(i)]));
  }
  if (normalize && peak > 1e-6f)
    for (float& x : fr) x /= peak;
}

void applySlewLimiter(std::array<float, kFrameSize>& fr, double upRunRise, double downRunRise) {
  const double upMax = upRunRise <= 1e-5 ? 1e6 : 2.0 / (std::clamp(upRunRise, 0.0, 1.0) * kFrameSize + 1.0);
  const double dnMax = downRunRise <= 1e-5 ? 1e6 : 2.0 / (std::clamp(downRunRise, 0.0, 1.0) * kFrameSize + 1.0);
  if (upMax >= 100.0 && dnMax >= 100.0) return;
  float cur = fr[kFrameSize - 1];
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < kFrameSize; ++i) {
      const double tgt = fr[static_cast<size_t>(i)];
      const double diff = tgt - cur;
      if (diff > upMax) cur += static_cast<float>(upMax);
      else if (diff < -dnMax) cur -= static_cast<float>(dnMax);
      else cur = static_cast<float>(tgt);
      if (pass == 1) fr[static_cast<size_t>(i)] = cur;
    }
  }
}

void applyWaveFolder(std::array<float, kFrameSize>& fr, double foldBoost) {
  const double g = std::clamp(foldBoost, 1.0, 32.0);
  if (g <= 1.0001) return;
  for (float& x : fr) {
    double v = static_cast<double>(x) * g;
    // Triangle wavefold into [-1, +1]
    double q = (v + 1.0) * 0.25;
    q -= std::floor(q);
    x = static_cast<float>(1.0 - 4.0 * std::fabs(q - 0.5));
  }
}

void applyWaveWarp(std::array<float, kFrameSize>& fr, double hPow, double vPow, bool hAsym, bool vAsym) {
  if (std::fabs(hPow) > 1e-4) {
    const std::array<float, kFrameSize> src = fr;
    for (int i = 0; i < kFrameSize; ++i) {
      const double p = static_cast<double>(i) / static_cast<double>(kFrameSize);
      double q;
      if (hAsym) {
        q = vitalPowerScale(p, hPow);
      } else {
        q = p < 0.5 ? 0.5 * vitalPowerScale(p * 2.0, hPow) : 0.5 + 0.5 * (1.0 - vitalPowerScale((1.0 - p) * 2.0, hPow));
      }
      const double idx = std::clamp(q, 0.0, 1.0) * static_cast<double>(kFrameSize);
      const int i0 = static_cast<int>(idx) & (kFrameSize - 1);
      const int i1 = (i0 + 1) & (kFrameSize - 1);
      const float f = static_cast<float>(idx - std::floor(idx));
      fr[static_cast<size_t>(i)] = src[static_cast<size_t>(i0)] + (src[static_cast<size_t>(i1)] - src[static_cast<size_t>(i0)]) * f;
    }
  }
  if (std::fabs(vPow) > 1e-4) {
    for (float& x : fr) {
      const double v = std::clamp(static_cast<double>(x), -1.0, 1.0);
      if (vAsym) {
        x = static_cast<float>(vitalPowerScale(0.5 * (v + 1.0), vPow) * 2.0 - 1.0);
      } else {
        const double a = vitalPowerScale(std::fabs(v), vPow);
        x = static_cast<float>(v < 0.0 ? -a : a);
      }
    }
  }
}

// ------------------------------------------------------------------ extra banks storage
std::mutex& vitalBanksMu() {
  static std::mutex m;
  return m;
}
std::vector<std::string>& vitalBanksStore() {
  static std::vector<std::string> v;
  return v;
}

bool isSafeZipPath(const std::string& name) {
  if (name.empty() || name[0] == '/' || name[0] == '\\') return false;
  if (name.find("..") != std::string::npos) return false;
  if (name.size() >= 2 && name[1] == ':') return false;
  return true;
}

std::string readVitalConfigDataDir(const fs::path& cfgPath) {
  std::error_code ec;
  if (!fs::is_regular_file(cfgPath, ec)) return "";
  std::ifstream in(cfgPath, std::ios::binary);
  if (!in) return "";
  const std::string txt((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  Json j;
  if (!jsonParse(txt, j) || !j.is(Json::Type::Object)) return "";
  return j.text("data_directory");
}

}  // namespace

// ------------------------------------------------------------------ LineGenerator
namespace vital {

bool isVitalPresetJson(const Json& root) {
  if (!root.is(Json::Type::Object)) return false;
  const Json* settings = root.find("settings");
  if (!settings || !settings->is(Json::Type::Object)) return false;
  if (const Json* sv = root.find("synth_version"); sv && sv->is(Json::Type::String)) return true;
  if (const Json* wts = settings->find("wavetables"); wts && wts->is(Json::Type::Array)) return true;
  return false;
}

bool decodeLineGenerator(const Json& lg, Curve& outCurve, std::vector<float>* outPowers, bool* outSmooth) {
  outCurve.clear();
  if (outPowers) outPowers->clear();
  if (outSmooth) *outSmooth = false;
  if (!lg.is(Json::Type::Object)) return false;
  const Json* pts = lg.find("points");
  if (!pts || !pts->is(Json::Type::Array) || pts->array.size() < 4) return false;
  const Json* pw = lg.find("powers");
  const bool smooth = jbool(lg, "smooth", false);
  if (outSmooth) *outSmooth = smooth;
  const int declared = static_cast<int>(jnum(lg, "num_points", static_cast<double>(pts->array.size() / 2)));
  const size_t n = std::min<size_t>({static_cast<size_t>(std::max(2, declared)), pts->array.size() / 2, 256});
  outCurve.reserve(n);
  if (outPowers) outPowers->reserve(n);
  for (size_t i = 0; i < n; ++i) {
    const auto& jx = pts->array[i * 2];
    const auto& jy = pts->array[i * 2 + 1];
    if (!jx.is(Json::Type::Number) || !jy.is(Json::Type::Number)) continue;
    const float x = static_cast<float>(std::clamp(std::isfinite(jx.number) ? jx.number : 0.0, 0.0, 1.0));
    // CRITICAL Y-AXIS INVERSION: Vital y=0 is top (+1), y=1 is bottom (0) -> Plasma y = 1 - vital_y!
    const float y = static_cast<float>(1.0 - std::clamp(std::isfinite(jy.number) ? jy.number : 0.0, 0.0, 1.0));
    // Vital powers[i] bends segment leaving point i (between point i and i+1).
    // Plasma CurvePt::c bends the segment ENDING at this point.
    float segPower = 0.f;
    if (pw && pw->is(Json::Type::Array) && i < pw->array.size() && pw->array[i].is(Json::Type::Number) && std::isfinite(pw->array[i].number))
      segPower = static_cast<float>(std::clamp(pw->array[i].number, -20.0, 20.0));
    float c = 0.f;
    if (i > 0 && pw && pw->is(Json::Type::Array) && (i - 1) < pw->array.size() && pw->array[i - 1].is(Json::Type::Number)) {
      const double pPrev = std::clamp(pw->array[i - 1].number, -20.0, 20.0);
      c = static_cast<float>(std::clamp(-pPrev / 8.0, -1.0, 1.0));
    }
    CurvePt cp{x, y, c};
    if (!outCurve.empty() && cp.x < outCurve.back().x) cp.x = outCurve.back().x;
    outCurve.push_back(cp);
    if (outPowers) outPowers->push_back(segPower);
  }
  return outCurve.size() >= 2;
}

double evalLineGenerator(const Curve& pts, const std::vector<float>& powers, bool smooth, double x) {
  if (pts.empty()) return 0.0;
  x = std::clamp(x, 0.0, 1.0);
  if (x <= pts.front().x) return pts.front().y;
  for (size_t i = 1; i < pts.size(); ++i) {
    const CurvePt& a = pts[i - 1];
    const CurvePt& b = pts[i];
    if (x <= b.x) {
      const double w = b.x - a.x;
      if (w <= 1e-9) return b.y;
      double t = (x - a.x) / w;
      const double p = (i - 1) < powers.size() ? static_cast<double>(powers[i - 1]) : -static_cast<double>(b.c) * 8.0;
      t = vitalPowerScale(t, p);
      if (smooth) t = 0.5 - 0.5 * std::cos(kPi * t);
      return a.y + (b.y - a.y) * t;
    }
  }
  return pts.back().y;
}

// ------------------------------------------------------------------ Wavetable Compiler
bool compileWavetable(const Json& wtObj, std::vector<std::vector<float>>& outFrames, std::string& outName) {
  outFrames.clear();
  outName = wtObj.text("name", "Vital Table");
  const bool fullNorm = jbool(wtObj, "full_normalize", true);
  const bool removeDc = jbool(wtObj, "remove_all_dc", true);
  const Json* groups = wtObj.find("groups");
  if (!groups || !groups->is(Json::Type::Array) || groups->array.empty()) return false;

  // Determine whether the wavetable is static (single frame at pos 0) or animated (256 frames).
  bool animated = false;
  for (const auto& grp : groups->array) {
    const Json* comps = grp.find("components");
    if (!comps || !comps->is(Json::Type::Array)) continue;
    for (const auto& comp : comps->array) {
      const std::string ctype = comp.text("type");
      if (ctype == "Shepard Tone" || ctype == "Shepard Tone Source") animated = true;
      if (const Json* kfs = comp.find("keyframes"); kfs && kfs->is(Json::Type::Array) && kfs->array.size() > 1) animated = true;
    }
  }
  const int numFrames = animated ? 256 : 1;
  std::vector<std::array<float, kFrameSize>> accum(static_cast<size_t>(numFrames));
  for (auto& f : accum) f.fill(0.f);

  const Fft& fft = fft2048();

  for (const auto& grp : groups->array) {
    const Json* comps = grp.find("components");
    if (!comps || !comps->is(Json::Type::Array) || comps->array.empty()) continue;

    std::vector<std::array<float, kFrameSize>> grpFrames(static_cast<size_t>(numFrames));
    for (auto& f : grpFrames) f.fill(0.f);

    // ---- 1. Source component (index 0)
    const Json& src = comps->array[0];
    const std::string stype = src.text("type");
    const int interpMode = static_cast<int>(std::lround(jnum(src, "interpolation", 1.0)));
    const int interpStyle = static_cast<int>(std::lround(jnum(src, "interpolation_style", 0.0)));
    const Json* kfs = src.find("keyframes");

    auto renderWaveFrames = [&](const std::vector<std::pair<double, std::array<float, kFrameSize>>>& wfs,
                                std::vector<std::array<float, kFrameSize>>& dst) {
      if (wfs.empty()) return;
      // Precompute spectra when Spectral interpolation (mode 2) is requested
      std::vector<std::array<float, kFrameSize / 2>> mags, phss;
      if (interpMode == 2 && wfs.size() > 1) {
        mags.resize(wfs.size());
        phss.resize(wfs.size());
        std::array<cpx, kFrameSize> tmp{};
        for (size_t k = 0; k < wfs.size(); ++k) {
          for (int i = 0; i < kFrameSize; ++i) tmp[static_cast<size_t>(i)] = cpx(wfs[k].second[static_cast<size_t>(i)], 0.f);
          fft.forward(tmp.data());
          for (int b = 0; b < kFrameSize / 2; ++b) {
            mags[k][static_cast<size_t>(b)] = std::abs(tmp[static_cast<size_t>(b)]);
            phss[k][static_cast<size_t>(b)] = std::arg(tmp[static_cast<size_t>(b)]);
          }
        }
      }
      std::array<cpx, kFrameSize> spec{};
      for (int f = 0; f < numFrames; ++f) {
        const double pos = static_cast<double>(f);
        if (wfs.size() == 1 || pos <= wfs.front().first) {
          dst[static_cast<size_t>(f)] = wfs.front().second;
          continue;
        }
        if (pos >= wfs.back().first) {
          dst[static_cast<size_t>(f)] = wfs.back().second;
          continue;
        }
        size_t hi = 1;
        while (hi + 1 < wfs.size() && pos > wfs[hi].first) ++hi;
        const size_t lo = hi - 1;
        const double span = std::max(1e-9, wfs[hi].first - wfs[lo].first);
        const double t = std::clamp((pos - wfs[lo].first) / span, 0.0, 1.0);
        if (interpMode == 0) {
          dst[static_cast<size_t>(f)] = wfs[lo].second;
        } else if (interpMode == 2 && !mags.empty()) {
          spec.fill(cpx(0, 0));
          for (int b = 1; b < kFrameSize / 2; ++b) {
            const float m = mags[lo][static_cast<size_t>(b)] + (mags[hi][static_cast<size_t>(b)] - mags[lo][static_cast<size_t>(b)]) * static_cast<float>(t);
            float dph = phss[hi][static_cast<size_t>(b)] - phss[lo][static_cast<size_t>(b)];
            while (dph > static_cast<float>(kPi)) dph -= static_cast<float>(kPi2);
            while (dph < -static_cast<float>(kPi)) dph += static_cast<float>(kPi2);
            const float ph = phss[lo][static_cast<size_t>(b)] + dph * static_cast<float>(t);
            const cpx v = std::polar(m, ph);
            spec[static_cast<size_t>(b)] = v;
            spec[static_cast<size_t>(kFrameSize - b)] = std::conj(v);
          }
          fft.inverse(spec.data());
          for (int i = 0; i < kFrameSize; ++i) dst[static_cast<size_t>(f)][static_cast<size_t>(i)] = spec[static_cast<size_t>(i)].real();
        } else if (interpStyle == 1 && wfs.size() >= 3) {
          const size_t p0 = lo > 0 ? lo - 1 : lo;
          const size_t p3 = hi + 1 < wfs.size() ? hi + 1 : hi;
          for (int i = 0; i < kFrameSize; ++i) {
            dst[static_cast<size_t>(f)][static_cast<size_t>(i)] = static_cast<float>(catmullRom(
                wfs[p0].second[static_cast<size_t>(i)], wfs[lo].second[static_cast<size_t>(i)],
                wfs[hi].second[static_cast<size_t>(i)], wfs[p3].second[static_cast<size_t>(i)], t));
          }
        } else {
          const float tf = static_cast<float>(t);
          for (int i = 0; i < kFrameSize; ++i) {
            const float a = wfs[lo].second[static_cast<size_t>(i)], b = wfs[hi].second[static_cast<size_t>(i)];
            dst[static_cast<size_t>(f)][static_cast<size_t>(i)] = a + (b - a) * tf;
          }
        }
      }
    };

    if (stype == "Wave Source" || stype == "Shepard Tone" || stype == "Shepard Tone Source") {
      std::vector<std::pair<double, std::array<float, kFrameSize>>> wfs;
      if (kfs && kfs->is(Json::Type::Array)) {
        for (const auto& kf : kfs->array) {
          const double pos = std::clamp(jnum(kf, "position", 0.0), 0.0, 255.0);
          const std::string b64 = kf.text("wave_data");
          const auto raw = decodeBase64(b64, size_t(kFrameSize) * 4 + 64);
          std::array<float, kFrameSize> fr{};
          if (raw.size() == static_cast<size_t>(kFrameSize) * 2) {
            for (size_t i = 0; i < kFrameSize; ++i)
              fr[i] = static_cast<int16_t>(rdU16(raw.data() + i * 2)) / 32768.f;
          } else {
            const size_t floats = std::min<size_t>(raw.size() / 4, kFrameSize);
            for (size_t i = 0; i < floats; ++i) {
              float v = 0.f;
              std::memcpy(&v, raw.data() + i * 4, 4);
              fr[i] = std::isfinite(v) ? v : 0.f;
            }
          }
          wfs.push_back({pos, fr});
        }
      }
      if (wfs.empty() && (stype == "Shepard Tone" || stype == "Shepard Tone Source")) {
        std::array<float, kFrameSize> saw{};
        for (int i = 0; i < kFrameSize; ++i) saw[static_cast<size_t>(i)] = std::sin(static_cast<float>(kPi2 * i / kFrameSize));
        wfs.push_back({0.0, saw});
      }
      std::sort(wfs.begin(), wfs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      renderWaveFrames(wfs, grpFrames);

      if ((stype == "Shepard Tone" || stype == "Shepard Tone Source") && numFrames > 1) {
        // Octave-shifted raised-cosine spectral envelope across the 256-frame cycle
        std::array<cpx, kFrameSize> baseSpec{}, outSpec{};
        for (int f = 0; f < numFrames; ++f) {
          const double frac = static_cast<double>(f) / static_cast<double>(numFrames);
          for (int i = 0; i < kFrameSize; ++i) baseSpec[static_cast<size_t>(i)] = cpx(grpFrames[static_cast<size_t>(f)][static_cast<size_t>(i)], 0.f);
          fft.forward(baseSpec.data());
          outSpec.fill(cpx(0, 0));
          for (int k = 1; k < kFrameSize / 2; ++k) {
            // Blend bin k with 2*k (octave up) weighted by smooth raised-cosine envelope
            const double logk = std::log2(static_cast<double>(k)) + frac;
            const double env = 0.5 - 0.5 * std::cos(kPi2 * std::clamp(logk / 10.0, 0.0, 1.0));
            const int k2 = k * 2;
            cpx v = baseSpec[static_cast<size_t>(k)] * static_cast<float>(env * (1.0 - frac));
            if (k2 < kFrameSize / 2) v += baseSpec[static_cast<size_t>(k)] * static_cast<float>(env * frac);
            outSpec[static_cast<size_t>(k)] += v;
            if (k2 < kFrameSize / 2) outSpec[static_cast<size_t>(k2)] += baseSpec[static_cast<size_t>(k)] * static_cast<float>(env * frac);
          }
          for (int k = 1; k < kFrameSize / 2; ++k) outSpec[static_cast<size_t>(kFrameSize - k)] = std::conj(outSpec[static_cast<size_t>(k)]);
          fft.inverse(outSpec.data());
          for (int i = 0; i < kFrameSize; ++i) grpFrames[static_cast<size_t>(f)][static_cast<size_t>(i)] = outSpec[static_cast<size_t>(i)].real();
        }
      }
    } else if (stype == "Line Source") {
      std::vector<std::pair<double, std::array<float, kFrameSize>>> wfs;
      if (kfs && kfs->is(Json::Type::Array)) {
        for (const auto& kf : kfs->array) {
          const double pos = std::clamp(jnum(kf, "position", 0.0), 0.0, 255.0);
          const double pull = jnum(kf, "pull_power", 0.0);
          Curve curve;
          std::vector<float> powers;
          bool smooth = false;
          const Json* line = kf.find("line");
          if (!line) line = &kf;
          if (decodeLineGenerator(*line, curve, &powers, &smooth)) {
            std::array<float, kFrameSize> fr{};
            for (int i = 0; i < kFrameSize; ++i) {
              const double x = static_cast<double>(i) / static_cast<double>(kFrameSize);
              const double y = evalLineGenerator(curve, powers, smooth, x);  // 0..1 (already Y-inverted!)
              double s = y * 2.0 - 1.0;
              if (std::fabs(pull) > 1e-4) {
                const double a = vitalPowerScale(std::fabs(s), pull);
                s = s < 0.0 ? -a : a;
              }
              fr[static_cast<size_t>(i)] = static_cast<float>(s);
            }
            wfs.push_back({pos, fr});
          }
        }
      }
      std::sort(wfs.begin(), wfs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
      renderWaveFrames(wfs, grpFrames);
    } else if (stype == "Audio File Source") {
      const auto raw = decodeBase64(src.text("audio_file"));
      std::vector<float> audio;
      int audioSr = static_cast<int>(jnum(src, "audio_sample_rate", 44100.0));
      if (!decodeWavBytes(raw, audio, audioSr)) {
        // Fallback: raw float32 samples
        const size_t n = raw.size() / 4;
        audio.resize(n, 0.f);
        for (size_t i = 0; i < n; ++i) {
          float v = 0.f;
          std::memcpy(&v, raw.data() + i * 4, 4);
          audio[i] = std::isfinite(v) ? v : 0.f;
        }
      }
      if (!audio.empty()) {
        const double defWin = std::clamp(jnum(src, "window_size", 2048.0), 16.0, 65536.0);
        const int phaseStyle = static_cast<int>(std::lround(jnum(src, "phase_style", 0.0)));
        const bool normGain = jbool(src, "normalize_gain", true);
        std::vector<KfScalar> startKfs, winKfs, fadeKfs;
        if (kfs && kfs->is(Json::Type::Array)) {
          for (const auto& kf : kfs->array) {
            const double p = std::clamp(jnum(kf, "position", 0.0), 0.0, 255.0);
            startKfs.push_back({p, jnum(kf, "start_position", 0.0)});
            winKfs.push_back({p, jnum(kf, "window_size", defWin)});
            fadeKfs.push_back({p, jnum(kf, "window_fade", 0.0)});
          }
        }
        auto sortK = [](std::vector<KfScalar>& v) {
          std::sort(v.begin(), v.end(), [](const KfScalar& a, const KfScalar& b) { return a.pos < b.pos; });
        };
        sortK(startKfs), sortK(winKfs), sortK(fadeKfs);
        std::array<cpx, kFrameSize> spec{};
        for (int f = 0; f < numFrames; ++f) {
          const double pos = static_cast<double>(f);
          const double st = std::max(0.0, interpScalar(startKfs, pos, 0.0));
          const double wsz = std::clamp(interpScalar(winKfs, pos, defWin), 16.0, 65536.0);
          const double fade = std::clamp(interpScalar(fadeKfs, pos, 0.0), 0.0, 1.0);
          std::array<float, kFrameSize>& fr = grpFrames[static_cast<size_t>(f)];
          float pk = 0.f;
          for (int i = 0; i < kFrameSize; ++i) {
            const double t = static_cast<double>(i) / static_cast<double>(kFrameSize);
            const double idx = st + t * wsz;
            const size_t i0 = std::min(audio.size() - 1, static_cast<size_t>(std::max(0.0, idx)));
            const size_t i1 = std::min(audio.size() - 1, i0 + 1);
            const float frac = static_cast<float>(idx - std::floor(idx));
            float s = audio[i0] + (audio[i1] - audio[i0]) * frac;
            if (fade > 1e-4) {
              const double edge = std::min(t, 1.0 - t) / (0.5 * fade);
              if (edge < 1.0) s *= static_cast<float>(0.5 - 0.5 * std::cos(kPi * edge));
            }
            fr[static_cast<size_t>(i)] = s;
            pk = std::max(pk, std::fabs(s));
          }
          if (phaseStyle == 1) {  // Clear: zero-phase spectrum
            for (int i = 0; i < kFrameSize; ++i) spec[static_cast<size_t>(i)] = cpx(fr[static_cast<size_t>(i)], 0.f);
            fft.forward(spec.data());
            spec[0] = cpx(0, 0);
            for (int b = 1; b < kFrameSize / 2; ++b) {
              const cpx v(std::abs(spec[static_cast<size_t>(b)]), 0.f);
              spec[static_cast<size_t>(b)] = v;
              spec[static_cast<size_t>(kFrameSize - b)] = v;
            }
            fft.inverse(spec.data());
            pk = 0.f;
            for (int i = 0; i < kFrameSize; ++i) {
              fr[static_cast<size_t>(i)] = spec[static_cast<size_t>(i)].real();
              pk = std::max(pk, std::fabs(fr[static_cast<size_t>(i)]));
            }
          }
          if (normGain && pk > 1e-6f)
            for (float& x : fr) x /= pk;
        }
      }
    }

    // ---- 2. Sequential Modifiers (index 1..)
    for (size_t ci = 1; ci < comps->array.size(); ++ci) {
      const Json& mod = comps->array[ci];
      const std::string mtype = mod.text("type");
      const Json* mkfs = mod.find("keyframes");
      auto readKfs = [&](const char* field, double def) {
        std::vector<KfScalar> v;
        if (mkfs && mkfs->is(Json::Type::Array))
          for (const auto& kf : mkfs->array) v.push_back({std::clamp(jnum(kf, "position", 0.0), 0.0, 255.0), jnum(kf, field, def)});
        std::sort(v.begin(), v.end(), [](const KfScalar& a, const KfScalar& b) { return a.pos < b.pos; });
        return v;
      };
      if (mtype == "Phase Shift") {
        const int pstyle = static_cast<int>(std::lround(jnum(mod, "phase_style", 0.0)));
        const double topMix = jnum(mod, "mix", 1.0);
        const auto phK = readKfs("phase", 0.0), mixK = readKfs("mix", topMix);
        for (int f = 0; f < numFrames; ++f)
          applyPhaseShift(grpFrames[static_cast<size_t>(f)], pstyle, interpScalar(phK, f, 0.0), interpScalar(mixK, f, topMix));
      } else if (mtype == "Wave Window") {
        const int wshape = static_cast<int>(std::lround(jnum(mod, "window_shape", 0.0)));
        const auto lK = readKfs("left_position", 0.0), rK = readKfs("right_position", 1.0);
        for (int f = 0; f < numFrames; ++f)
          applyWaveWindow(grpFrames[static_cast<size_t>(f)], wshape, interpScalar(lK, f, 0.0), interpScalar(rK, f, 1.0));
      } else if (mtype == "Frequency Filter") {
        const int fstyle = static_cast<int>(std::lround(jnum(mod, "style", 0.0)));
        const bool norm = jbool(mod, "normalize", true);
        const auto cK = readKfs("cutoff", 4.0), sK = readKfs("shape", 0.5);
        for (int f = 0; f < numFrames; ++f)
          applyFreqFilter(grpFrames[static_cast<size_t>(f)], fstyle, interpScalar(cK, f, 4.0), interpScalar(sK, f, 0.5), norm);
      } else if (mtype == "Slew Limiter") {
        const auto uK = readKfs("up_run_rise", 0.0), dK = readKfs("down_run_rise", 0.0);
        for (int f = 0; f < numFrames; ++f)
          applySlewLimiter(grpFrames[static_cast<size_t>(f)], interpScalar(uK, f, 0.0), interpScalar(dK, f, 0.0));
      } else if (mtype == "Wave Folder") {
        const auto fK = readKfs("fold_boost", 1.0);
        for (int f = 0; f < numFrames; ++f) applyWaveFolder(grpFrames[static_cast<size_t>(f)], interpScalar(fK, f, 1.0));
      } else if (mtype == "Wave Warp") {
        const bool hA = jbool(mod, "horizontal_asymmetric", false), vA = jbool(mod, "vertical_asymmetric", false);
        const auto hK = readKfs("horizontal_power", 0.0), vK = readKfs("vertical_power", 0.0);
        for (int f = 0; f < numFrames; ++f)
          applyWaveWarp(grpFrames[static_cast<size_t>(f)], interpScalar(hK, f, 0.0), interpScalar(vK, f, 0.0), hA, vA);
      }
    }

    // Sum group into accumulator
    for (int f = 0; f < numFrames; ++f)
      for (int i = 0; i < kFrameSize; ++i) accum[static_cast<size_t>(f)][static_cast<size_t>(i)] += grpFrames[static_cast<size_t>(f)][static_cast<size_t>(i)];
  }

  // DC removal & normalization
  float globalPeak = 0.f;
  for (int f = 0; f < numFrames; ++f) {
    auto& fr = accum[static_cast<size_t>(f)];
    if (removeDc) {
      double mean = 0.0;
      for (float x : fr) mean += x;
      mean /= static_cast<double>(kFrameSize);
      for (float& x : fr) x -= static_cast<float>(mean);
    }
    float pk = 0.f;
    for (float x : fr) pk = std::max(pk, std::fabs(x));
    globalPeak = std::max(globalPeak, pk);
    if (!fullNorm && pk > 1e-6f)
      for (float& x : fr) x /= pk;
  }
  if (fullNorm && globalPeak > 1e-6f)
    for (auto& fr : accum)
      for (float& x : fr) x /= globalPeak;

  outFrames.resize(static_cast<size_t>(numFrames));
  for (int f = 0; f < numFrames; ++f)
    outFrames[static_cast<size_t>(f)].assign(accum[static_cast<size_t>(f)].begin(), accum[static_cast<size_t>(f)].end());
  return !outFrames.empty();
}

// ------------------------------------------------------------------ Vital Preset Importer
bool importVitalJson(const Json& root, const std::string& fallbackName, PluginState& out, ImportReport& rep) {
  rep = ImportReport{};
  const Json* settingsPtr = root.find("settings");
  if (!settingsPtr || !settingsPtr->is(Json::Type::Object)) {
    rep.error = "missing Vital settings object";
    return false;
  }
  const Json& S = *settingsPtr;
  out = defaultPluginState(kType);
  Model m = defaultModel();
  m.vital.active = true;

  auto setP = [&](int k, double v) {
    if (k >= 0 && k < static_cast<int>(out.params.size()) && std::isfinite(v)) {
      out.params[static_cast<size_t>(k)] = static_cast<float>(v);
      ++rep.mapped;
    }
  };

  // ---- Metadata & Macros
  m.presetName = root.text("preset_name");
  if (m.presetName.empty()) m.presetName = fallbackName;
  m.author = root.text("author");
  m.description = root.text("comments");
  const std::string style = root.text("preset_style");
  if (!style.empty()) m.tags.push_back(style);
  for (int i = 0; i < 4; ++i) {
    const std::string mk = "macro" + std::to_string(i + 1);
    const std::string mn = root.text(mk);
    if (!mn.empty()) m.macroName[static_cast<size_t>(i)] = mn;
    setP(macroP(i), std::clamp(jnumStr(S, "macro_control_" + std::to_string(i + 1), 0.0), 0.0, 1.0));
  }

  // ---- Voice & Global Settings
  const int poly = std::clamp(static_cast<int>(std::lround(jnum(S, "polyphony", 8.0))), 1, kMaxVoices);
  setP(G_Poly, poly);
  setP(G_Mono, poly == 1 ? 1.0 : 0.0);
  setP(G_Legato, jnum(S, "legato", 0.0) >= 0.5 ? 1.0 : 0.0);
  const int prio = std::clamp(static_cast<int>(std::lround(jnum(S, "voice_priority", 0.0))), 0, 4);
  setP(G_Priority, std::min(prio, 3));
  setP(G_MasterTune, std::clamp(jnum(S, "voice_tune", 0.0) * 100.0, -100.0, 100.0));
  setP(G_Transpose, std::clamp(jnum(S, "voice_transpose", 0.0), -48.0, 48.0));
  const double pb = std::clamp(jnum(S, "pitch_bend_range", 2.0), 0.0, 48.0);
  setP(G_BendUp, pb);
  setP(G_BendDown, -pb);
  const double portaLog = jnum(S, "portamento_time", -10.0);
  setP(G_PortaTime, portaLog <= -9.9 ? 0.0 : portaTimeInv(std::exp2(std::clamp(portaLog, -10.0, 4.0))));
  setP(G_PortaCurve, std::clamp(jnum(S, "portamento_slope", 0.0) / 8.0, -1.0, 1.0));
  setP(G_PortaAlways, jnum(S, "portamento_force", 0.0) >= 0.5 ? 1.0 : 0.0);
  setP(G_PortaScaled, jnum(S, "portamento_scale", 0.0) >= 0.5 ? 1.0 : 0.0);
  const int os = std::clamp(static_cast<int>(std::lround(jnum(S, "oversampling", 1.0))), 0, 3);
  setP(G_Quality, os == 0 ? 0.0 : os == 1 ? 1.0 : 2.0);
  // Vital volume: stored 0..7399.44, the engine reads sqrt(stored) - 80 dB (default 5473.04 =
  // -6.02 dB, top +6.02 dB; -80 dB or less is silence). Plasma's master knob tops out at +3 dB
  // (masterGain(v) = 1.41253754 v^2), so any gain above that goes on the voice amp (busGain(v) = 4 v^2,
  // unity at 0.5).
  const double volDb = vitalVolumeDb(jnum(S, "volume", 5473.0404));
  const double volGain = volDb <= -80.0 ? 0.0 : std::pow(10.0, std::min(volDb, 12.2) / 20.0) * kVitalOutputTrim;
  if (volGain <= 1.41253754) {
    setP(G_MasterVol, std::clamp(std::sqrt(volGain / 1.41253754), 0.0, 1.0));
    setP(G_Amp, 0.5);
  } else {
    setP(G_MasterVol, 1.0);
    setP(G_Amp, std::clamp(0.5 * std::sqrt(volGain / 1.41253754), 0.0, 1.0));
  }
  // velocity_track is -1..1 in Vital (negative: softer notes louder)
  m.vital.velocityTrack = static_cast<float>(std::clamp(jnum(S, "velocity_track", 0.0), -1.0, 1.0));

  // ---- Helper: map Vital destination (0=F1, 1=F2, 2=Dual, 3=FX/Main, 4=Direct)
  auto mapDest = [&](int routeIdx, int vitalDest, bool& dualFull) {
    dualFull = false;
    switch (vitalDest) {
      case 0: setP(routeP(routeIdx, R_Dest), RouteFilter); setP(routeP(routeIdx, R_Balance), -1.0); break;
      case 1: setP(routeP(routeIdx, R_Dest), RouteFilter); setP(routeP(routeIdx, R_Balance), 1.0); break;
      case 2: setP(routeP(routeIdx, R_Dest), RouteFilter); setP(routeP(routeIdx, R_Balance), 0.0); dualFull = true; break;
      case 3: setP(routeP(routeIdx, R_Dest), RouteMain); break;
      case 4: setP(routeP(routeIdx, R_Dest), RouteDirect); break;
      default: setP(routeP(routeIdx, R_Dest), RouteMain); break;
    }
  };

  // ---- Oscillators 1..3
  const Json* wts = S.find("wavetables");
  for (int o = 0; o < kOscs; ++o) {
    const std::string pfx = "osc_" + std::to_string(o + 1) + "_";
    const bool on = jnumStr(S, pfx + "on", o == 0 ? 1.0 : 0.0) >= 0.5;
    setP(oscP(o, O_Enable), on ? 1.0 : 0.0);
    setP(oscP(o, O_Type), OscWavetable);
    // Vital squares the level (gain = level^2), as Plasma's levelGain does: the stored value carries over
    const double lvl = std::clamp(jnumStr(S, pfx + "level", 0.70710678), 0.0, 1.0);
    setP(oscP(o, O_Level), lvl);
    setP(oscP(o, O_Pan), std::clamp(jnumStr(S, pfx + "pan", 0.0), -1.0, 1.0));
    const int tr = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "transpose", 0.0))), -48, 48);
    const int oct = std::clamp(tr / 12, -4, 4);
    setP(oscP(o, O_Octave), oct);
    setP(oscP(o, O_Semi), std::clamp(tr - oct * 12, -12, 12));
    setP(oscP(o, O_Fine), std::clamp(jnumStr(S, pfx + "tune", 0.0) * 100.0, -100.0, 100.0));
    setP(oscP(o, O_WtPos), std::clamp(jnumStr(S, pfx + "wave_frame", 0.0) / 256.0, 0.0, 1.0));
    setP(oscP(o, O_UniWtPos), std::clamp(jnumStr(S, pfx + "frame_spread", 0.0) / 128.0, -1.0, 1.0));
    // Vital's phase 0.5 starts its frame where Plasma's 0 does (measured: the init saw wraps half a
    // cycle apart otherwise)
    {
      const double ph = std::clamp(jnumStr(S, pfx + "phase", 0.5), 0.0, 1.0) + 0.5;
      setP(oscP(o, O_Phase), ph - std::floor(ph));
    }
    setP(oscP(o, O_RandPhase), std::clamp(jnumStr(S, pfx + "random_phase", 1.0), 0.0, 1.0));
    setP(oscP(o, O_Smooth), jnumStr(S, pfx + "smooth_interpolation", 1.0) >= 0.5 ? 1.0 : 0.0);
    setP(oscP(o, O_PitchTrack), jnumStr(S, pfx + "midi_track", 1.0) >= 0.5 ? 1.0 : 0.0);
    setP(oscP(o, O_Unison), std::clamp(jnumStr(S, pfx + "unison_voices", 1.0), 1.0, 16.0));
    const double detVal = std::clamp(jnumStr(S, pfx + "unison_detune", 2.0), 0.0, 10.0);
    const double detRange = std::clamp(jnumStr(S, pfx + "detune_range", 2.0), 0.0, 48.0);
    setP(oscP(o, O_UniDetune), detVal / 10.0);
    setP(oscP(o, O_UniRange), detRange);
    setP(oscP(o, O_UniBlend), std::clamp(jnumStr(S, pfx + "unison_blend", 0.8), 0.0, 1.0));
    setP(oscP(o, O_UniWidth), std::clamp(jnumStr(S, pfx + "stereo_spread", 1.0), 0.0, 1.0));

    VitalOscExt& vo = m.vital.osc[static_cast<size_t>(o)];
    vo.detunePower = static_cast<float>(std::clamp(jnumStr(S, pfx + "detune_power", 1.5), -5.0, 5.0));
    vo.stackStyle = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "stack_style", 0.0))), 0, 10);
    vo.randPhaseVital = true;
    // Mirror compatible stack styles onto Plasma's O_UniStack for UI display
    static const int kStackToPlasma[11] = {0, 7, 8, 1, 2, 5, 0, 0, 0, 0, 0};
    setP(oscP(o, O_UniStack), kStackToPlasma[vo.stackStyle]);

    // Phase/Freq distortion warp
    // Vital's list: 0 None, 1 Sync, 2 Formant, 3 Quantize, 4 Bend, 5 Squeeze, 6 Pulse, 7 / 8 FM from
    // the other two oscillators, 9 FM from the sample, 10 / 11 RM from the other oscillators, 12 RM
    // from the sample. The engine numbers FM 7..10 (10 = sample) and RM 11..14 (14 = sample).
    static const int kDistToEngine[13] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 14};
    vo.distType = kDistToEngine[std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "distortion_type", 0.0))), 0, 12)];
    vo.distAmount = static_cast<float>(std::clamp(jnumStr(S, pfx + "distortion_amount", 0.5), 0.0, 1.0));
    vo.distPhase = static_cast<float>(std::clamp(jnumStr(S, pfx + "distortion_phase", 0.5), 0.0, 1.0));
    vo.distSpread = static_cast<float>(std::clamp(jnumStr(S, pfx + "distortion_spread", 0.0), -0.5, 0.5));
    // Mirror onto Plasma O_Warp1 for UI inspection & matrix modulation
    setP(oscP(o, O_Warp1), vo.distAmount);
    setP(oscP(o, O_Warp1Var), vo.distPhase);
    setP(oscP(o, O_UniWarp1), std::clamp(vo.distSpread * 2.0f, -1.f, 1.f));
    switch (vo.distType) {
      case 1: setP(oscP(o, O_Warp1Mode), 1); break;   // Sync
      case 3: setP(oscP(o, O_Warp1Mode), 15); break;  // Quantize
      case 4: setP(oscP(o, O_Warp1Mode), 4); break;   // Bend
      case 6: setP(oscP(o, O_Warp1Mode), 5); break;   // PWM
      default: setP(oscP(o, O_Warp1Mode), 0); break;  // Handled by Vital warp engine
    }

    // Spectral morph
    vo.specType = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "spectral_morph_type", 0.0))), 0, 11);
    vo.specAmount = static_cast<float>(std::clamp(jnumStr(S, pfx + "spectral_morph_amount", 0.5), 0.0, 1.0));
    vo.specSpread = static_cast<float>(std::clamp(jnumStr(S, pfx + "spectral_morph_spread", 0.0), -0.5, 0.5));
    setP(oscP(o, O_Warp2), vo.specAmount);
    setP(oscP(o, O_UniWarp2), std::clamp(vo.specSpread * 2.0f, -1.f, 1.f));

    // Destination routing (default Osc 1 -> Filter 1, Osc 2 -> Filter 1, Osc 3 -> Filter 1 in Vital)
    const int dest = static_cast<int>(std::lround(jnumStr(S, pfx + "destination", 0.0)));
    mapDest(RtA + o, dest, vo.dualFullSend);

    // Compile embedded wavetable
    if (wts && wts->is(Json::Type::Array) && static_cast<size_t>(o) < wts->array.size()) {
      std::vector<std::vector<float>> frames;
      std::string wtName;
      if (compileWavetable(wts->array[static_cast<size_t>(o)], frames, wtName)) {
        m.osc[static_cast<size_t>(o)].table = "custom";
        m.osc[static_cast<size_t>(o)].tableName = wtName;
        m.osc[static_cast<size_t>(o)].frames = std::move(frames);
        setP(oscP(o, O_Table), 0);
      }
    }
  }

  // ---- Embedded Sample / Noise Oscillator
  const bool smpOn = jnum(S, "sample_on", 0.0) >= 0.5;
  setP(noiseP(N_Enable), smpOn ? 1.0 : 0.0);
  setP(noiseP(N_Level), std::clamp(jnum(S, "sample_level", 0.70710678), 0.0, 1.0));  // gain = level^2 in both
  setP(noiseP(N_Pan), std::clamp(jnum(S, "sample_pan", 0.0), -1.0, 1.0));
  setP(noiseP(N_Pitch), std::clamp(jnum(S, "sample_transpose", 0.0), -48.0, 48.0));
  setP(noiseP(N_Fine), std::clamp(jnum(S, "sample_tune", 0.0), -1.0, 1.0));
  setP(noiseP(N_PitchTrack), jnum(S, "sample_keytrack", 0.0) >= 0.5 ? 1.0 : 0.0);
  setP(noiseP(N_OneShot), jnum(S, "sample_loop", 1.0) >= 0.5 ? 0.0 : 1.0);
  setP(noiseP(N_RandPhase), jnum(S, "sample_random_phase", 0.0) >= 0.5 ? 1.0 : 0.0);
  m.vital.sampleBounce = jnum(S, "sample_bounce", 0.0) >= 0.5;
  mapDest(RtNoise, static_cast<int>(std::lround(jnum(S, "sample_destination", 3.0))), m.vital.sampleDualFull);

  if (const Json* smp = S.find("sample"); smp && smp->is(Json::Type::Object)) {
    const std::string b64L = smp->text("samples");
    const std::string b64R = smp->text("samples_stereo");
    const int sr = std::clamp(static_cast<int>(std::lround(jnum(*smp, "sample_rate", 44100.0))), 1000, 384000);
    const std::string sname = smp->text("name", "Vital Sample");
    if (!b64L.empty()) {
      const auto rawL = decodeBase64(b64L);
      std::vector<std::vector<float>> ch;
      std::vector<float> wavMono;
      int wavSr = sr;
      if (decodeWavBytes(rawL, wavMono, wavSr)) {
        ch.push_back(std::move(wavMono));
        m.noiseFile = addMedia(m, sname + ".wav", wavSr, ch);
        setP(noiseP(N_Type), 0);  // User File
      } else if (rawL.size() >= 2) {
        const size_t n = rawL.size() / 2;
        std::vector<float> L(n);
        for (size_t i = 0; i < n; ++i) L[i] = static_cast<int16_t>(rdU16(rawL.data() + i * 2)) / 32768.f;
        ch.push_back(std::move(L));
        if (!b64R.empty()) {
          const auto rawR = decodeBase64(b64R);
          const size_t nr = rawR.size() / 2;
          std::vector<float> R(n, 0.f);
          for (size_t i = 0; i < std::min(n, nr); ++i) R[i] = static_cast<int16_t>(rdU16(rawR.data() + i * 2)) / 32768.f;
          ch.push_back(std::move(R));
        }
        m.noiseFile = addMedia(m, sname + ".wav", sr, ch);
        setP(noiseP(N_Type), 0);  // User File
      }
    }
  }

  // ---- Filters 1 & 2
  auto readVitalFilter = [&](const std::string& pfx, VitalFiltExt& vf, bool isFx) {
    vf.active = true;
    vf.model = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "model", 0.0))), 0, 7);
    vf.style = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "style", 0.0))), 0, 5);
    vf.blend = static_cast<float>(std::clamp(jnumStr(S, pfx + "blend", 0.0), 0.0, 2.0));
    vf.blendTranspose = static_cast<float>(std::clamp(jnumStr(S, pfx + "blend_transpose", 42.0), 0.0, 84.0));
    vf.keytrack = static_cast<float>(std::clamp(jnumStr(S, pfx + "keytrack", 0.0), -1.0, 1.0));
    vf.driveDb = static_cast<float>(std::clamp(jnumStr(S, pfx + "drive", 0.0), 0.0, 20.0));
    vf.formantX = static_cast<float>(std::clamp(jnumStr(S, pfx + "formant_x", 0.5), 0.0, 1.0));
    vf.formantY = static_cast<float>(std::clamp(jnumStr(S, pfx + "formant_y", 0.5), 0.0, 1.0));
    vf.formantTranspose = static_cast<float>(std::clamp(jnumStr(S, pfx + "formant_transpose", 0.0), -12.0, 12.0));
    vf.formantRes = static_cast<float>(std::clamp(jnumStr(S, pfx + "formant_resonance", 0.85), 0.3, 1.0));
    vf.formantSpread = static_cast<float>(std::clamp(jnumStr(S, pfx + "formant_spread", 0.0), -1.0, 1.0));
    (void)isFx;
  };

  for (int f = 0; f < kFilters; ++f) {
    const std::string pfx = "filter_" + std::to_string(f + 1) + "_";
    const bool on = jnumStr(S, pfx + "on", 0.0) >= 0.5;
    setP(filtP(f, F_Enable), on ? 1.0 : 0.0);
    VitalFiltExt& vf = m.vital.filt[static_cast<size_t>(f)];
    readVitalFilter(pfx, vf, false);
    setP(filtP(f, F_Type), mapVitalFilterType(vf.model, vf.style));
    const double cutMidi = std::clamp(jnumStr(S, pfx + "cutoff", 60.0), 8.0, 136.0);
    setP(filtP(f, F_Freq), std::clamp(cutMidi / 136.9282, 0.0, 1.0));
    setP(filtP(f, F_Res), std::clamp(jnumStr(S, pfx + "resonance", 0.5), 0.0, 1.0));
    setP(filtP(f, F_Drive), std::clamp(vf.driveDb / 20.0, 0.0, 1.0));
    setP(filtP(f, F_Var), std::clamp(vf.blend * 0.5, 0.0, 1.0));
    setP(filtP(f, F_Wet), std::clamp(jnumStr(S, pfx + "mix", 1.0), 0.0, 1.0));
    setP(filtP(f, F_KeyTrack), std::fabs(vf.keytrack) >= 0.5f ? 1.0 : 0.0);
    setP(filtP(f, F_X), vf.formantX);
    setP(filtP(f, F_Y), vf.formantY);
    setP(filtP(f, F_Stereo), std::clamp(0.5 + 0.5 * vf.formantSpread, 0.0, 1.0));
    setP(filtP(f, F_Level), 0.5);  // unity
    setP(routeP(RtF1 + f, R_Dest), RouteMain);
  }
  if (jnum(S, "filter_2_filter_input", 0.0) >= 0.5) setP(routeP(RtF1, R_Dest), 0);  // F1 -> F2
  else if (jnum(S, "filter_1_filter_input", 0.0) >= 0.5) setP(routeP(RtF2, R_Dest), 0);  // F2 -> F1

  // ---- Envelopes 1..6
  for (int e = 0; e < 6; ++e) {
    const std::string pfx = "env_" + std::to_string(e + 1) + "_";
    // Vital stores the times on a quartic scale: seconds = stored^4 (delay / hold 0..1.414 = 0..4 s,
    // attack / decay / release 0..2.378 = 0..32 s). Defaults: attack 0.1495 (0.5 ms), decay 1 (1 s),
    // release 0.5476 (90 ms), sustain 1 (linear level; the voice squares envelope 1 at its output).
    const double delay = vitalQuartic(std::clamp(jnumStr(S, pfx + "delay", 0.0), 0.0, 1.4142135624));
    const double atk = vitalQuartic(std::clamp(jnumStr(S, pfx + "attack", 0.1495), 0.0, 2.37842));
    const double hold = vitalQuartic(std::clamp(jnumStr(S, pfx + "hold", 0.0), 0.0, 1.4142135624));
    const double dec = vitalQuartic(std::clamp(jnumStr(S, pfx + "decay", 1.0), 0.0, 2.37842));
    const double sus = std::clamp(jnumStr(S, pfx + "sustain", 1.0), 0.0, 1.0);
    const double rel = vitalQuartic(std::clamp(jnumStr(S, pfx + "release", 0.5476), 0.0, 2.37842));
    const double atkP = std::clamp(jnumStr(S, pfx + "attack_power", 0.0), -20.0, 20.0);
    const double decP = std::clamp(jnumStr(S, pfx + "decay_power", -2.0), -20.0, 20.0);
    const double relP = std::clamp(jnumStr(S, pfx + "release_power", -2.0), -20.0, 20.0);
    VitalEnvExt& ve = m.vital.env[static_cast<size_t>(e)];
    ve.delay = static_cast<float>(delay);
    // the stage shape is powerScale(t, power): Vital bends the attack by -attack_power and the
    // decay / release by their own power (positive = slow start)
    ve.atkPower = static_cast<float>(-atkP);
    ve.decPower = static_cast<float>(decP);
    ve.relPower = static_cast<float>(relP);
    ve.attack = static_cast<float>(atk);
    ve.hold = static_cast<float>(hold);
    ve.decay = static_cast<float>(dec);
    ve.sustain = static_cast<float>(sus);
    ve.release = static_cast<float>(rel);
    if (e < kEnvs) {
      setP(envP(e, E_Attack), envTimeInv(atk));
      setP(envP(e, E_Hold), envTimeInv(hold));
      setP(envP(e, E_Decay), envTimeInv(dec));
      setP(envP(e, E_Sustain), std::sqrt(sus));  // Plasma levelGain(v) = v^2
      setP(envP(e, E_Release), envTimeInv(rel));
      // the curve knobs for display (Plasma's own law: k = 8 (curve - 50) / 50, k = -power)
      setP(envP(e, E_CurveA), std::clamp(50.0 + atkP * 6.25, 0.0, 100.0));
      setP(envP(e, E_CurveD), std::clamp(50.0 - decP * 6.25, 0.0, 100.0));
      setP(envP(e, E_CurveR), std::clamp(50.0 - relP * 6.25, 0.0, 100.0));
    }
  }

  // ---- LFOs 1..8
  const Json* lfosArr = S.find("lfos");
  setP(tailP(T_LfoLaw), 1.0);  // seconds-based rise/delay law
  for (int l = 0; l < 8; ++l) {
    const std::string pfx = "lfo_" + std::to_string(l + 1) + "_";
    const int sync = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "sync", 1.0))), 0, 4);
    const int syncType = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "sync_type", 0.0))), 0, 5);
    const double freqLog = std::clamp(jnumStr(S, pfx + "frequency", 1.0), -7.0, 9.0);
    const double hz = std::exp2(freqLog);
    const int tempoIdx = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "tempo", 7.0))), 0, 12);
    const bool bpm = (sync >= 1 && sync <= 3);
    setP(lfoP(l, L_Bpm), bpm ? 1.0 : 0.0);
    setP(lfoP(l, L_Dot), sync == 2 ? 1.0 : 0.0);
    setP(lfoP(l, L_Trip), sync == 3 ? 1.0 : 0.0);
    if (bpm) {
      setP(lfoP(l, L_Rate), vitalTempoToPlasmaLfoNorm(tempoIdx));
      setP(lfoP(l, L_Rate10x), 0.0);
    } else {
      const bool x10 = hz > 100.0;
      setP(lfoP(l, L_Rate10x), x10 ? 1.0 : 0.0);
      setP(lfoP(l, L_Rate), std::clamp(lfoHzInv(hz, x10), 0.0, 1.0));
    }
    // sync_type: 0 Trigger, 1 Sync (free, tempo-anchored), 2 Envelope, 3 Sustain Envelope, 4 Loop
    // Point (plays once, then loops from the phase knob: the same as Trigger at phase 0), 5 Loop Hold
    // (loops up to the phase knob while held, then plays out: nearest is the one-shot envelope)
    if (syncType == 1) {
      setP(lfoP(l, L_Mode), LfoFree);
      setP(lfoP(l, L_Anchor), 1.0);
    } else if (syncType == 4) {
      setP(lfoP(l, L_Mode), LfoRetrig);
      setP(lfoP(l, L_Anchor), 0.0);
    } else if (syncType >= 2) {
      setP(lfoP(l, L_Mode), LfoEnvelope);
      setP(lfoP(l, L_Anchor), 0.0);
    } else {
      setP(lfoP(l, L_Mode), LfoRetrig);
      setP(lfoP(l, L_Anchor), 0.0);
    }
    // (Loop Point starts at 0 and only loops from the phase knob)
    setP(lfoP(l, L_Phase), syncType == 4 ? 0.0 : std::clamp(jnumStr(S, pfx + "phase", 0.0), 0.0, 1.0));
    const double dly = std::clamp(jnumStr(S, pfx + "delay_time", 0.0), 0.0, 4.0);
    const double fade = std::clamp(jnumStr(S, pfx + "fade_time", 0.0), 0.0, 8.0);
    setP(lfoP(l, L_Delay), std::clamp(std::sqrt(dly / 16.0), 0.0, 1.0));
    setP(lfoP(l, L_Rise), std::clamp(std::sqrt(fade / 16.0), 0.0, 1.0));
    // smoothing: smooth_mode on, smooth_time stored as log2 seconds (-10..4, default -7.5); the
    // smoother is a one-pole with a half-life of 0.2 x that time (time constant 0.2 t / ln 2)
    const bool smOn = jnumStr(S, pfx + "smooth_mode", 1.0) >= 0.5;
    const double smSecs = vitalExp2(std::clamp(jnumStr(S, pfx + "smooth_time", -7.5), -10.0, 4.0));
    const double smTau = smOn && smSecs * 0.2 > 0.0002 ? smSecs * 0.2 / 0.69314718056 : 0.0;
    const double smTime = smTau;
    setP(lfoP(l, L_Smooth), smTau > 0.0 ? std::clamp(1.0 - std::pow(0.00339 / std::max(0.00339, smTau), 1.0 / 1.8), 0.01, 0.99) : 0.0);

    VitalLfoExt& vl = m.vital.lfo[static_cast<size_t>(l)];
    vl.stereo = static_cast<float>(std::clamp(jnumStr(S, pfx + "stereo", 0.0), -0.5, 0.5));
    vl.smoothTime = static_cast<float>(smTime);
    vl.syncMode = sync;
    vl.keytrackSemi = static_cast<float>(jnumStr(S, pfx + "keytrack_transpose", 0.0) + jnumStr(S, pfx + "keytrack_tune", 0.0));

    if (lfosArr && lfosArr->is(Json::Type::Array) && static_cast<size_t>(l) < lfosArr->array.size()) {
      const Json& lg = lfosArr->array[static_cast<size_t>(l)];
      if (decodeLineGenerator(lg, m.lfo[static_cast<size_t>(l)].pts, &vl.powers, &vl.smoothCurve)) {
        m.lfo[static_cast<size_t>(l)].name = lg.text("name", "Vital LFO");
        setP(lfoP(l, L_Shape), 0);  // Custom
      }
    }
  }

  // ---- Random Generators 1..4
  for (int r = 0; r < 4; ++r) {
    const std::string pfx = "random_" + std::to_string(r + 1) + "_";
    VitalRandExt& vr = m.vital.rand[static_cast<size_t>(r)];
    vr.style = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "style", 0.0))), 0, 3);
    vr.freqHz = static_cast<float>(std::exp2(std::clamp(jnumStr(S, pfx + "frequency", 1.0), -7.0, 9.0)));
    const int tidx = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "tempo", 8.0))), 0, 12);
    vr.sync = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "sync", 1.0))), 0, 4);
    double beats = vitalTempoBeats(tidx);
    if (beats <= 0.0) beats = 1e9;  // Freeze
    if (vr.sync == 2) beats *= 1.5;
    else if (vr.sync == 3) beats *= 2.0 / 3.0;
    vr.tempoBeats = static_cast<float>(std::max(0.015625, beats));
    vr.syncType = std::clamp(static_cast<int>(std::lround(jnumStr(S, pfx + "sync_type", 0.0))), 0, 1);
    vr.stereo = jnumStr(S, pfx + "stereo", 0.0) >= 0.5;
    vr.keytrackSemi = static_cast<float>(jnumStr(S, pfx + "keytrack_transpose", 0.0) + jnumStr(S, pfx + "keytrack_tune", 0.0));
  }

  // ---- 9-Slot Reorderable FX Rack (exact Lehmer decode of effect_chain_order)
  int fxOrder[9] = {0, 1, 2, 3, 4, 5, 6, 7, 8};
  decodeVitalFxOrder(jnum(S, "effect_chain_order", 0.0), fxOrder);
  // Map Vital effect enum (0..8) to its slot index in Plasma's rack
  int vitalFxSlot[9];
  for (int i = 0; i < 9; ++i) vitalFxSlot[fxOrder[i]] = i;

  auto initFxSlot = [&](int slot, int fxType, bool on) {
    setP(fxP(slot, X_Type), fxType);
    setP(fxP(slot, X_On), on ? 1.0 : 0.0);
    const auto& defs = fxParams(fxType);
    for (size_t i = 0; i < defs.size(); ++i) setP(fxP(slot, X_P0 + static_cast<int>(i)), fxDefaultNorm(fxType, static_cast<int>(i)));
    m.fx.push_back({slot, 0, -1, 0});
  };
  auto setFxP = [&](int slot, int fxType, const char* key, double plain) {
    const int idx = fxParamIndex(fxType, key);
    if (idx >= 0) setP(fxP(slot, X_P0 + idx), fxNorm(fxType, idx, plain));
  };
  auto setFxN = [&](int slot, int fxType, const char* key, double norm) {
    const int idx = fxParamIndex(fxType, key);
    if (idx >= 0) setP(fxP(slot, X_P0 + idx), std::clamp(norm, 0.0, 1.0));
  };

  for (int pos = 0; pos < 9; ++pos) {
    const int ve = fxOrder[pos];
    const int slot = pos;
    switch (ve) {
      case 0: {  // Chorus
        const bool on = jnum(S, "chorus_on", 0.0) >= 0.5;
        initFxSlot(slot, FxChorus, on);
        setFxP(slot, FxChorus, "kParamWet", std::clamp(jnum(S, "chorus_dry_wet", 0.5), 0.0, 1.0) * 100.0);
        const int sync = static_cast<int>(std::lround(jnum(S, "chorus_sync", 1.0)));
        setFxP(slot, FxChorus, "kParamBeatSync", sync > 0 ? 1.0 : 0.0);
        if (sync > 0) setFxN(slot, FxChorus, "kParamRate", vitalTempoToPlasmaLfoNorm(static_cast<int>(std::lround(jnum(S, "chorus_tempo", 4.0)))));
        else setFxP(slot, FxChorus, "kParamRate", std::clamp(std::exp2(jnum(S, "chorus_frequency", -2.0)), 0.01, 20.0));
        setFxP(slot, FxChorus, "kParamDelay", std::clamp(std::exp2(jnum(S, "chorus_delay_1", -9.0)) * 1000.0, 0.1, 20.0));
        setFxP(slot, FxChorus, "kParamDelay2", std::clamp(std::exp2(jnum(S, "chorus_delay_2", -7.0)) * 1000.0, 0.1, 20.0));
        setFxP(slot, FxChorus, "kParamDepth", std::clamp(jnum(S, "chorus_mod_depth", 0.5), 0.0, 1.0) * 20.0);
        const double fb = std::clamp(jnum(S, "chorus_feedback", 0.4), -0.95, 0.95);
        setFxP(slot, FxChorus, "kParamFeedback", std::fabs(fb) * 100.0);
        const double cutHz = midiToHz(std::clamp(jnum(S, "chorus_cutoff", 60.0), 8.0, 136.0));
        setFxP(slot, FxChorus, "kParamFilt", std::clamp(cutHz, 50.0, 20000.0));
        m.vital.chorus.active = true;
        // chorus_voices 1..4 counts groups of four voices (4..16 delay lines)
        m.vital.chorus.voices = 4 * std::clamp(static_cast<int>(std::lround(jnum(S, "chorus_voices", 4.0))), 1, 4);
        m.vital.chorus.feedback = static_cast<float>(fb);
        m.vital.chorus.cutoffHz = static_cast<float>(cutHz);
        m.vital.chorus.spread = static_cast<float>(std::clamp(jnum(S, "chorus_spread", 1.0), 0.0, 1.0));
        break;
      }
      case 1: {  // Compressor (Vital 3-Band OTT)
        const bool on = jnum(S, "compressor_on", 0.0) >= 0.5;
        initFxSlot(slot, FxComp, on);
        const int bands = std::clamp(static_cast<int>(std::lround(jnum(S, "compressor_enabled_bands", 0.0))), 0, 3);
        const double mix = std::clamp(jnum(S, "compressor_mix", 1.0), 0.0, 1.0);
        const double atk = std::clamp(jnum(S, "compressor_attack", 0.5), 0.0, 1.0);
        const double rel = std::clamp(jnum(S, "compressor_release", 0.5), 0.0, 1.0);
        setFxP(slot, FxComp, "kParamWet", mix * 100.0);
        setFxP(slot, FxComp, "kParamMultiband", bands == 3 ? 0.0 : 1.0);
        setFxP(slot, FxComp, "kParamAttack", 0.1 + atk * atk * 100.0);
        setFxP(slot, FxComp, "kParamRelease", 1.0 + rel * rel * 500.0);
        setFxP(slot, FxComp, "kParamXoverLow", 120.0);
        setFxP(slot, FxComp, "kParamXoverHi", 2500.0);
        static const char* const kBName[3] = {"low", "band", "high"};
        static const char* const kPGain[3] = {"kParamGain0", "kParamGain1", "kParamGain2"};
        m.vital.comp.active = true;
        m.vital.comp.enabledBands = bands;
        m.vital.comp.attack = static_cast<float>(atk);
        m.vital.comp.release = static_cast<float>(rel);
        m.vital.comp.mix = static_cast<float>(mix);
        // Vital's defaults per band (low, band, high); a lower ratio below 0 expands
        static const double kUpT[3] = {-28.0, -25.0, -30.0}, kLoT[3] = {-35.0, -36.0, -35.0};
        static const double kUpR[3] = {0.9, 0.857, 1.0}, kGain[3] = {16.3, 11.7, 16.3};
        for (int b = 0; b < 3; ++b) {
          const std::string bp = std::string("compressor_") + kBName[b] + "_";
          m.vital.comp.upperThresh[b] = static_cast<float>(std::clamp(jnumStr(S, bp + "upper_threshold", kUpT[b]), -80.0, 0.0));
          m.vital.comp.lowerThresh[b] = static_cast<float>(std::clamp(jnumStr(S, bp + "lower_threshold", kLoT[b]), -80.0, 0.0));
          m.vital.comp.upperRatio[b] = static_cast<float>(std::clamp(jnumStr(S, bp + "upper_ratio", kUpR[b]), 0.0, 1.0));
          m.vital.comp.lowerRatio[b] = static_cast<float>(std::clamp(jnumStr(S, bp + "lower_ratio", 0.8), -1.0, 1.0));
          m.vital.comp.gainDb[b] = static_cast<float>(std::clamp(jnumStr(S, bp + "gain", kGain[b]), -30.0, 30.0));
          setFxP(slot, FxComp, kPGain[b], std::clamp<double>(m.vital.comp.gainDb[b], -24.0, 24.0));
        }
        break;
      }
      case 2: {  // Delay
        const bool on = jnum(S, "delay_on", 0.0) >= 0.5;
        initFxSlot(slot, FxDelay, on);
        setFxP(slot, FxDelay, "kParamWet", std::clamp(jnum(S, "delay_dry_wet", 0.3), 0.0, 1.0) * 100.0);
        const int dstyle = std::clamp(static_cast<int>(std::lround(jnum(S, "delay_style", 0.0))), 0, 3);
        const int syncL = static_cast<int>(std::lround(jnum(S, "delay_sync", 1.0)));
        const int syncR = static_cast<int>(std::lround(jnum(S, "delay_aux_sync", 1.0)));
        setFxP(slot, FxDelay, "kParamBeatSync", syncL > 0 ? 1.0 : 0.0);
        setFxP(slot, FxDelay, "kParamLink", dstyle == 0 ? 1.0 : 0.0);
        setFxP(slot, FxDelay, "kParamMode", dstyle >= 2 ? 1.0 : 0.0);
        auto mapDelayTime = [&](bool synced, int tempoI, double freqLog, int syncMode) {
          if (synced) {
            double b = vitalTempoBeats(tempoI);
            if (syncMode == 2) b *= 1.5;
            else if (syncMode == 3) b *= 2.0 / 3.0;
            // Classic Plasma delay synced beats table: 0.0625..4.0
            static const double kB[16] = {0.0625, 0.125, 1.0 / 6, 0.1875, 0.25, 1.0 / 3, 0.375, 0.5, 2.0 / 3, 0.75, 1.0, 4.0 / 3, 1.5, 2.0, 3.0, 4.0};
            int best = 7;
            double bestErr = 1e9;
            for (int k = 0; k < 16; ++k) {
              const double e = std::fabs(kB[k] - b);
              if (e < bestErr) bestErr = e, best = k;
            }
            return static_cast<double>(best) / 15.0;
          }
          const double sec = std::clamp(1.0 / std::max(0.25, std::exp2(freqLog)), 0.001, 2.0);
          return std::clamp(std::sqrt((sec - 0.001) / 1.999), 0.0, 1.0);
        };
        setFxN(slot, FxDelay, "kParamTimeL", mapDelayTime(syncL > 0, static_cast<int>(std::lround(jnum(S, "delay_tempo", 9.0))), jnum(S, "delay_frequency", 2.0), syncL));
        setFxN(slot, FxDelay, "kParamTimeR", mapDelayTime(syncR > 0, static_cast<int>(std::lround(jnum(S, "delay_aux_tempo", 9.0))), jnum(S, "delay_aux_frequency", 2.0), syncR));
        const double fb = std::clamp(jnum(S, "delay_feedback", 0.5), -1.0, 1.0);
        setFxP(slot, FxDelay, "kParamFeedback", std::fabs(fb) * 100.0);
        const double cutHz = midiToHz(std::clamp(jnum(S, "delay_filter_cutoff", 60.0), 8.0, 136.0));
        setFxP(slot, FxDelay, "kParamFreq", std::clamp(cutHz, 40.0, 18000.0));
        m.vital.delay.active = true;
        m.vital.delay.style = dstyle;
        m.vital.delay.feedback = static_cast<float>(fb);
        m.vital.delay.cutoffHz = static_cast<float>(cutHz);
        m.vital.delay.spread = static_cast<float>(std::clamp(jnum(S, "delay_filter_spread", 1.0), 0.0, 1.0));
        break;
      }
      case 3: {  // Distortion
        const bool on = jnum(S, "distortion_on", 0.0) >= 0.5;
        initFxSlot(slot, FxDistortion, on);
        const int dtype = std::clamp(static_cast<int>(std::lround(jnum(S, "distortion_type", 0.0))), 0, 5);
        const double driveDb = std::clamp(jnum(S, "distortion_drive", 0.0), -30.0, 30.0);
        const double mix = std::clamp(jnum(S, "distortion_mix", 1.0), 0.0, 1.0);
        const int forder = std::clamp(static_cast<int>(std::lround(jnum(S, "distortion_filter_order", 0.0))), 0, 2);
        const double fcutMidi = std::clamp(jnum(S, "distortion_filter_cutoff", 80.0), 8.0, 136.0);
        const double freso = std::clamp(jnum(S, "distortion_filter_resonance", 0.5), 0.0, 1.0);
        const double fblend = std::clamp(jnum(S, "distortion_filter_blend", 0.0), 0.0, 2.0);
        static const int kDistMap[6] = {1, 2, 5, 6, 8, 8};  // Soft, Hard, LinFold, SinFold, BitCrush->8, DownSample->8
        setFxP(slot, FxDistortion, "kParamMode", kDistMap[dtype]);
        setFxP(slot, FxDistortion, "kParamDrive", std::clamp((driveDb + 30.0) / 60.0, 0.0, 1.0) * 100.0);
        setFxP(slot, FxDistortion, "kParamWet", mix * 100.0);
        setFxP(slot, FxDistortion, "kParamPrePost", forder);
        setFxN(slot, FxDistortion, "kParamFreq", std::clamp(fcutMidi / 136.9282, 0.0, 1.0));
        setFxP(slot, FxDistortion, "kParamLPHP", fblend * 50.0);
        m.vital.dist.active = true;
        m.vital.dist.type = dtype;
        m.vital.dist.driveDb = static_cast<float>(driveDb);
        m.vital.dist.mix = static_cast<float>(mix);
        m.vital.dist.filtOrder = forder;
        m.vital.dist.filtCutoffHz = static_cast<float>(midiToHz(fcutMidi));
        m.vital.dist.filtReso = static_cast<float>(freso);
        m.vital.dist.filtBlend = static_cast<float>(fblend);
        break;
      }
      case 4: {  // 3-Band EQ
        const bool on = jnum(S, "eq_on", 0.0) >= 0.5;
        initFxSlot(slot, FxEq, on);
        const double lHz = midiToHz(std::clamp(jnum(S, "eq_low_cutoff", 40.0), 8.0, 136.0));
        const double lGain = std::clamp(jnum(S, "eq_low_gain", 0.0), -15.0, 15.0);
        const double lRes = std::clamp(jnum(S, "eq_low_resonance", 0.316), 0.0, 1.0);
        const int lMode = std::clamp(static_cast<int>(std::lround(jnum(S, "eq_low_mode", 0.0))), 0, 1);
        const double bHz = midiToHz(std::clamp(jnum(S, "eq_band_cutoff", 80.0), 8.0, 136.0));
        const double bGain = std::clamp(jnum(S, "eq_band_gain", 0.0), -15.0, 15.0);
        const double bRes = std::clamp(jnum(S, "eq_band_resonance", 0.447), 0.0, 1.0);
        const int bMode = std::clamp(static_cast<int>(std::lround(jnum(S, "eq_band_mode", 0.0))), 0, 1);
        const double hHz = midiToHz(std::clamp(jnum(S, "eq_high_cutoff", 100.0), 8.0, 136.0));
        const double hGain = std::clamp(jnum(S, "eq_high_gain", 0.0), -15.0, 15.0);
        const double hRes = std::clamp(jnum(S, "eq_high_resonance", 0.316), 0.0, 1.0);
        const int hMode = std::clamp(static_cast<int>(std::lround(jnum(S, "eq_high_mode", 0.0))), 0, 1);
        setFxP(slot, FxEq, "kParamFreq1", std::clamp(lHz, 20.0, 20000.0));
        setFxP(slot, FxEq, "kParamGain1", lGain);
        setFxP(slot, FxEq, "kParamReso1", lRes * 100.0);
        setFxP(slot, FxEq, "kParamType1", lMode == 1 ? 2.0 : 0.0);
        setFxP(slot, FxEq, "kParamFreq2", std::clamp(hHz, 20.0, 20000.0));
        setFxP(slot, FxEq, "kParamGain2", hGain);
        setFxP(slot, FxEq, "kParamReso2", hRes * 100.0);
        setFxP(slot, FxEq, "kParamType2", hMode == 1 ? 2.0 : 0.0);
        m.vital.eq.active = true;
        m.vital.eq.lowHz = static_cast<float>(lHz), m.vital.eq.lowGainDb = static_cast<float>(lGain), m.vital.eq.lowReso = static_cast<float>(lRes), m.vital.eq.lowMode = lMode;
        m.vital.eq.bandHz = static_cast<float>(bHz), m.vital.eq.bandGainDb = static_cast<float>(bGain), m.vital.eq.bandReso = static_cast<float>(bRes), m.vital.eq.bandMode = bMode;
        m.vital.eq.highHz = static_cast<float>(hHz), m.vital.eq.highGainDb = static_cast<float>(hGain), m.vital.eq.highReso = static_cast<float>(hRes), m.vital.eq.highMode = hMode;
        break;
      }
      case 5: {  // Filter FX
        const bool on = jnum(S, "filter_fx_on", 0.0) >= 0.5;
        initFxSlot(slot, FxFilter, on);
        readVitalFilter("filter_fx_", m.vital.filtFx, true);
        setFxP(slot, FxFilter, "kParamType", mapVitalFilterType(m.vital.filtFx.model, m.vital.filtFx.style));
        setFxN(slot, FxFilter, "kParamFreq", std::clamp(jnum(S, "filter_fx_cutoff", 60.0) / 136.9282, 0.0, 1.0));
        setFxP(slot, FxFilter, "kParamReso", std::clamp(jnum(S, "filter_fx_resonance", 0.5), 0.0, 1.0) * 100.0);
        setFxP(slot, FxFilter, "kParamDrive", std::clamp(m.vital.filtFx.driveDb / 20.0, 0.0, 1.0) * 100.0);
        setFxP(slot, FxFilter, "kParamVar", std::clamp(m.vital.filtFx.blend * 50.0, 0.0, 100.0));
        setFxP(slot, FxFilter, "kParamWet", std::clamp(jnum(S, "filter_fx_mix", 1.0), 0.0, 1.0) * 100.0);
        setFxP(slot, FxFilter, "kParamX", m.vital.filtFx.formantX);
        setFxP(slot, FxFilter, "kParamY", m.vital.filtFx.formantY);
        break;
      }
      case 6: {  // Flanger
        const bool on = jnum(S, "flanger_on", 0.0) >= 0.5;
        initFxSlot(slot, FxFlanger, on);
        setFxP(slot, FxFlanger, "kParamWet", std::clamp(jnum(S, "flanger_dry_wet", 0.5), 0.0, 1.0) * 100.0);
        const int sync = static_cast<int>(std::lround(jnum(S, "flanger_sync", 1.0)));
        setFxP(slot, FxFlanger, "kParamBeatSync", sync > 0 ? 1.0 : 0.0);
        if (sync > 0) setFxN(slot, FxFlanger, "kParamRate", vitalTempoToPlasmaLfoNorm(static_cast<int>(std::lround(jnum(S, "flanger_tempo", 4.0)))));
        else setFxP(slot, FxFlanger, "kParamRate", std::clamp(std::exp2(jnum(S, "flanger_frequency", -2.0)), 0.01, 20.0));
        setFxP(slot, FxFlanger, "kParamDepth", std::clamp(jnum(S, "flanger_mod_depth", 0.5), 0.0, 1.0) * 100.0);
        const double fb = std::clamp(jnum(S, "flanger_feedback", 0.5), -1.0, 1.0);
        setFxP(slot, FxFlanger, "kParamFeedback", std::fabs(fb) * 100.0);
        setFxP(slot, FxFlanger, "kParamWidth", std::clamp(jnum(S, "flanger_phase_offset", 0.333), 0.0, 1.0) * 360.0);
        m.vital.flanger.active = true;
        m.vital.flanger.centerHz = static_cast<float>(midiToHz(std::clamp(jnum(S, "flanger_center", 64.0), 8.0, 136.0)));
        m.vital.flanger.feedback = static_cast<float>(fb);
        break;
      }
      case 7: {  // Phaser
        const bool on = jnum(S, "phaser_on", 0.0) >= 0.5;
        initFxSlot(slot, FxPhaser, on);
        setFxP(slot, FxPhaser, "kParamWet", std::clamp(jnum(S, "phaser_dry_wet", 1.0), 0.0, 1.0) * 100.0);
        const int sync = static_cast<int>(std::lround(jnum(S, "phaser_sync", 1.0)));
        setFxP(slot, FxPhaser, "kParamBeatSync", sync > 0 ? 1.0 : 0.0);
        if (sync > 0) setFxN(slot, FxPhaser, "kParamRate", vitalTempoToPlasmaLfoNorm(static_cast<int>(std::lround(jnum(S, "phaser_tempo", 3.0)))));
        else setFxP(slot, FxPhaser, "kParamRate", std::clamp(std::exp2(jnum(S, "phaser_frequency", -2.0)), 0.01, 20.0));
        setFxP(slot, FxPhaser, "kParamFreq", std::clamp(midiToHz(std::clamp(jnum(S, "phaser_center", 80.0), 8.0, 136.0)), 20.0, 18000.0));
        setFxP(slot, FxPhaser, "kParamDepth", std::clamp(jnum(S, "phaser_mod_depth", 24.0) / 48.0, 0.0, 1.0) * 100.0);
        setFxP(slot, FxPhaser, "kParamFeedback", std::clamp(jnum(S, "phaser_feedback", 0.5), 0.0, 1.0) * 100.0);
        setFxP(slot, FxPhaser, "kParamDepth2", std::clamp(jnum(S, "phaser_blend", 1.0) * 0.5, 0.0, 1.0));
        setFxP(slot, FxPhaser, "kParamWidth", std::clamp(jnum(S, "phaser_phase_offset", 0.333), 0.0, 1.0) * 360.0);
        setFxP(slot, FxPhaser, "kParamNumPoles", 4.0);
        break;
      }
      case 8: {  // Reverb
        const bool on = jnum(S, "reverb_on", 0.0) >= 0.5;
        initFxSlot(slot, FxReverb, on);
        setFxP(slot, FxReverb, "kParamWet", std::clamp(jnum(S, "reverb_dry_wet", 0.25), 0.0, 1.0) * 100.0);
        setFxP(slot, FxReverb, "kParamSize", std::clamp(jnum(S, "reverb_size", 0.5), 0.0, 1.0) * 100.0);
        // Vital decay_time in log2 seconds (-6..6 -> 0.015..64 s) -> Plasma feedback 0..100
        const double decSec = std::exp2(std::clamp(jnum(S, "reverb_decay_time", 0.0), -6.0, 6.0));
        const double fbNorm = std::clamp((std::log2(decSec) + 4.0) / 8.0, 0.0, 1.0);
        setFxP(slot, FxReverb, "kParamFeedback", fbNorm * 100.0);
        setFxP(slot, FxReverb, "kParamType", 1.0);  // Hall
        const double preLo = std::clamp(jnum(S, "reverb_pre_low_cutoff", 0.0) / 128.0, 0.0, 1.0);
        const double preHi = 1.0 - std::clamp(jnum(S, "reverb_pre_high_cutoff", 110.0) / 128.0, 0.0, 1.0);
        setFxP(slot, FxReverb, "kParamFreq", preLo * 100.0);
        setFxP(slot, FxReverb, "kParamFreqB", preHi * 100.0);
        setFxP(slot, FxReverb, "kParamSpinDepth", std::clamp(jnum(S, "reverb_chorus_amount", 0.2), 0.0, 1.0) * 100.0);
        setFxP(slot, FxReverb, "kParamSpinRate", std::clamp(std::exp2(jnum(S, "reverb_chorus_frequency", -2.0)) / 4.0, 0.0, 1.0) * 100.0);
        setFxP(slot, FxReverb, "kParamPreDelay", std::clamp(jnum(S, "reverb_delay", 0.0), 0.0, 0.3));
        break;
      }
      default: break;
    }
  }

  // ---- Modulation Matrix (up to 64 connections)
  // Vital's connection: out = (source - 0.5 x bipolar) x amount x (max - min) of the destination,
  // added to the destination's stored value before its scale (quadratic, quartic, exponential...).
  // Plasma adds a route's offset to the destination knob (0..1), so each amount becomes the knob
  // change its Vital swing makes at the preset's own setting (a secant: exact on linear ranges).
  auto mapVitalSource = [](const std::string& s, int& plasmaSrc, int& vitalSrc) -> bool {
    plasmaSrc = SrcNone;
    vitalSrc = 0;
    if (s.empty()) return false;
    if (s.rfind("env_", 0) == 0 && s.size() == 5) {
      const int e = s[4] - '1';
      if (e >= 0 && e < 4) { plasmaSrc = SrcEnv1 + e; return true; }
      if (e == 4 || e == 5) { plasmaSrc = SrcFixed; vitalSrc = 5 + (e - 4); return true; }
    }
    if (s.rfind("lfo_", 0) == 0 && s.size() == 5) {
      const int l = s[4] - '1';
      if (l >= 0 && l < 8) { plasmaSrc = SrcLfo1 + l; return true; }
    }
    if (s.rfind("random_", 0) == 0 && s.size() == 8) {
      const int r = s[7] - '1';
      if (r >= 0 && r < 4) { plasmaSrc = SrcFixed; vitalSrc = 1 + r; return true; }
    }
    if (s.rfind("macro_control_", 0) == 0 && s.size() == 15) {
      const int mc = s[14] - '1';
      if (mc >= 0 && mc < 4) { plasmaSrc = SrcMacro1 + mc; return true; }
    }
    if (s == "velocity") { plasmaSrc = SrcVelo; return true; }
    if (s == "note") { plasmaSrc = SrcNote; return true; }
    if (s == "note_in_octave") { plasmaSrc = SrcFixed; vitalSrc = 8; return true; }
    if (s == "aftertouch") { plasmaSrc = SrcAftertouch; return true; }
    if (s == "mod_wheel") { plasmaSrc = SrcModWheel; return true; }
    if (s == "pitch_wheel") { plasmaSrc = SrcPitchBend; return true; }
    if (s == "slide") { plasmaSrc = SrcExprY; return true; }
    if (s == "lift") { plasmaSrc = SrcReleaseVelo; return true; }
    if (s == "random") { plasmaSrc = SrcRand1; return true; }
    if (s == "stereo") { plasmaSrc = SrcFixed; vitalSrc = 7; return true; }
    return false;
  };

  // A destination: the Plasma knob (or Vital extension), Vital's stored range, and the knob value
  // (0..1) a stored Vital value lands on. ext > 0: a Vital-only extension (n.vOff[ext]) that takes
  // the offset in Vital's own units.
  struct DestMap {
    int param = -1;
    int ext = 0;
    double lo = 0, hi = 1;
    std::function<double(double)> knob;  // Vital stored value -> Plasma knob 0..1
    bool linear = false;                 // knob() is a straight line: evaluate past the ends (both synths clamp the sum)
  };
  const PluginInfo* pinfo = findPlugin(kType);
  auto knobOf = [pinfo](int k, double plain) {
    if (!pinfo || k < 0 || k >= static_cast<int>(pinfo->params.size())) return plain;
    const ParamDesc& d = pinfo->params[static_cast<size_t>(k)];
    const double lo = d.min, hi = d.kind == ParamKind::Choice ? static_cast<double>(d.choices.size() - 1) : d.max;
    if (hi <= lo) return 0.0;
    if (d.kind == ParamKind::Continuous && d.scale == ParamScale::Log && lo > 0) return std::log(std::max(plain, lo) / lo) / std::log(hi / lo);
    return (plain - lo) / (hi - lo);
  };
  auto lin = [&](int k, double lo, double hi, double mul, double add) {
    DestMap d;
    d.param = k, d.lo = lo, d.hi = hi;
    d.knob = [=](double v) { return knobOf(k, v * mul + add); };
    d.linear = !(pinfo && k >= 0 && k < static_cast<int>(pinfo->params.size()) && pinfo->params[static_cast<size_t>(k)].scale == ParamScale::Log);
    return d;
  };
  auto ext = [&](int k, int e, double lo, double hi) {
    DestMap d;
    d.param = k, d.ext = e, d.lo = lo, d.hi = hi;
    d.knob = [](double v) { return v; };
    return d;
  };
  auto fxDest = [&](int vitalFxIdx, int fxType, const char* key, double lo, double hi, std::function<double(double)> plain) {
    DestMap d;
    const int slot = vitalFxSlot[vitalFxIdx];
    const int p = fxParamIndex(fxType, key);
    if (slot < 0 || p < 0) return d;
    d.param = fxP(slot, X_P0 + p), d.lo = lo, d.hi = hi;
    d.knob = [=](double v) { return fxNorm(fxType, p, plain(v)); };
    return d;
  };
  auto envTimeKnob = [&](int k, double hi) {
    DestMap d;
    d.param = k, d.lo = 0, d.hi = hi;
    d.knob = [](double v) { return envTimeInv(vitalQuartic(std::max(0.0, v))); };
    return d;
  };
  auto midiHz = [](double v) { return midiToHz(v); };
  auto mapVitalDest = [&](const std::string& d, DestMap& dmOut) -> bool {
    dmOut = DestMap{};
    if (d.empty()) return false;
    if (d.rfind("osc_", 0) == 0 && d.size() > 6 && d[4] >= '1' && d[4] <= '3' && d[5] == '_') {
      const int o = d[4] - '1';
      const std::string k = d.substr(6);
      if (k == "level") dmOut = lin(oscP(o, O_Level), 0, 1, 1, 0);
      else if (k == "pan") dmOut = lin(oscP(o, O_Pan), -1, 1, 1, 0);
      else if (k == "wave_frame") dmOut = lin(oscP(o, O_WtPos), 0, 256, 1.0 / 256.0, 0);
      else if (k == "frame_spread") dmOut = lin(oscP(o, O_UniWtPos), -128, 128, 1.0 / 128.0, 0);
      else if (k == "phase") dmOut = lin(oscP(o, O_Phase), 0, 1, 1, 0);
      else if (k == "random_phase") dmOut = lin(oscP(o, O_RandPhase), 0, 1, 1, 0);
      else if (k == "transpose") dmOut = lin(oscP(o, O_Coarse), -48, 48, 1, 0);
      else if (k == "tune") dmOut = lin(oscP(o, O_Coarse), -1, 1, 1, 0);  // through coarse: Vital lets tune + modulation pass 1 st
      else if (k == "unison_detune") dmOut = lin(oscP(o, O_UniDetune), 0, 10, 0.1, 0);
      else if (k == "unison_blend") dmOut = lin(oscP(o, O_UniBlend), 0, 1, 1, 0);
      else if (k == "stereo_spread") dmOut = lin(oscP(o, O_UniWidth), 0, 1, 1, 0);
      else if (k == "distortion_amount") dmOut = ext(oscP(o, O_Warp1), 4 + o, 0, 1);
      else if (k == "distortion_phase") dmOut = lin(oscP(o, O_Warp1Var), 0, 1, 1, 0);
      else if (k == "spectral_morph_amount") dmOut = ext(oscP(o, O_Warp2), 1 + o, 0, 1);
      return dmOut.param >= 0;
    }
    if (d.rfind("sample_", 0) == 0) {
      const std::string k = d.substr(7);
      if (k == "level") dmOut = lin(noiseP(N_Level), 0, 1, 1, 0);
      else if (k == "pan") dmOut = lin(noiseP(N_Pan), -1, 1, 1, 0);
      else if (k == "transpose") dmOut = lin(noiseP(N_Pitch), -48, 48, 1, 0);
      else if (k == "tune") dmOut = lin(noiseP(N_Pitch), -1, 1, 1, 0);
      return dmOut.param >= 0;
    }
    if (d.rfind("filter_", 0) == 0 && d.size() > 9 && (d[7] == '1' || d[7] == '2') && d[8] == '_') {
      const int f = d[7] - '1';
      const std::string k = d.substr(9);
      if (k == "cutoff") dmOut = lin(filtP(f, F_Freq), 8, 136, 1.0 / 136.9282, 0);
      else if (k == "resonance") dmOut = lin(filtP(f, F_Res), 0, 1, 1, 0);
      else if (k == "drive") dmOut = lin(filtP(f, F_Drive), 0, 20, 1.0 / 20.0, 0);
      else if (k == "mix") dmOut = lin(filtP(f, F_Wet), 0, 1, 1, 0);
      else if (k == "blend") dmOut = ext(filtP(f, F_Var), 7 + f, 0, 2);
      else if (k == "formant_x") dmOut = ext(filtP(f, F_X), 9 + f, 0, 1);
      else if (k == "formant_y") dmOut = ext(filtP(f, F_Y), 11 + f, 0, 1);
      else if (k == "blend_transpose") dmOut = ext(filtP(f, F_Var), 13 + f, 0, 84);
      return dmOut.param >= 0;
    }
    if (d.rfind("env_", 0) == 0 && d.size() > 6 && d[4] >= '1' && d[4] <= '4' && d[5] == '_') {
      const int e = d[4] - '1';
      const std::string k = d.substr(6);
      if (k == "attack") dmOut = envTimeKnob(envP(e, E_Attack), 2.37842);
      else if (k == "hold") dmOut = envTimeKnob(envP(e, E_Hold), 1.4142135624);
      else if (k == "decay") dmOut = envTimeKnob(envP(e, E_Decay), 2.37842);
      else if (k == "release") dmOut = envTimeKnob(envP(e, E_Release), 2.37842);
      else if (k == "sustain") {
        dmOut.param = envP(e, E_Sustain), dmOut.lo = 0, dmOut.hi = 1;
        dmOut.knob = [](double v) { return std::sqrt(std::clamp(v, 0.0, 1.0)); };
      }
      return dmOut.param >= 0;
    }
    if (d.rfind("lfo_", 0) == 0 && d.size() > 6 && d[4] >= '1' && d[4] <= '8' && d[5] == '_') {
      const int l = d[4] - '1';
      const std::string k = d.substr(6);
      if (k == "frequency") {
        dmOut.param = lfoP(l, L_Rate), dmOut.lo = -7, dmOut.hi = 9;
        dmOut.knob = [](double v) { return std::clamp(lfoHzInv(vitalExp2(v), false), 0.0, 1.0); };
      } else if (k == "tempo") {
        dmOut.param = lfoP(l, L_Rate), dmOut.lo = 0, dmOut.hi = 12;
        dmOut.knob = [](double v) { return static_cast<double>(vitalTempoToPlasmaLfoNorm(static_cast<int>(std::lround(v)))); };
      } else if (k == "phase") {
        dmOut = lin(lfoP(l, L_Phase), 0, 1, 1, 0);
      }
      return dmOut.param >= 0;
    }
    if (d.rfind("macro_control_", 0) == 0 && d.size() == 15) {
      const int mc = d[14] - '1';
      if (mc >= 0 && mc < 4) dmOut = lin(macroP(mc), 0, 1, 1, 0);
      return dmOut.param >= 0;
    }
    auto pct = [](double v) { return v * 100.0; };
    auto mag100 = [](double v) { return std::fabs(v) * 100.0; };
    if (d == "chorus_dry_wet") dmOut = fxDest(0, FxChorus, "kParamWet", 0, 1, pct);
    else if (d == "chorus_mod_depth") dmOut = fxDest(0, FxChorus, "kParamDepth", 0, 1, [](double v) { return v * 20.0; });
    else if (d == "chorus_feedback") dmOut = fxDest(0, FxChorus, "kParamFeedback", -0.95, 0.95, mag100);
    else if (d == "compressor_mix") dmOut = fxDest(1, FxComp, "kParamWet", 0, 1, pct);
    else if (d == "delay_dry_wet") dmOut = fxDest(2, FxDelay, "kParamWet", 0, 1, pct);
    else if (d == "delay_feedback") dmOut = fxDest(2, FxDelay, "kParamFeedback", -1, 1, mag100);
    else if (d == "delay_filter_cutoff") dmOut = fxDest(2, FxDelay, "kParamFreq", 8, 136, [=](double v) { return std::clamp(midiHz(v), 40.0, 18000.0); });
    else if (d == "distortion_drive") dmOut = fxDest(3, FxDistortion, "kParamDrive", -30, 30, [](double v) { return (v + 30.0) / 60.0 * 100.0; });
    else if (d == "distortion_mix") dmOut = fxDest(3, FxDistortion, "kParamWet", 0, 1, pct);
    else if (d == "distortion_filter_cutoff") {
      const int slot = vitalFxSlot[3], p = fxParamIndex(FxDistortion, "kParamFreq");
      if (slot >= 0 && p >= 0) dmOut.param = fxP(slot, X_P0 + p), dmOut.lo = 8, dmOut.hi = 136, dmOut.knob = [](double v) { return std::clamp(v / 136.9282, 0.0, 1.0); };
    } else if (d == "eq_low_gain") dmOut = fxDest(4, FxEq, "kParamGain1", -15, 15, [](double v) { return v; });
    else if (d == "eq_high_gain") dmOut = fxDest(4, FxEq, "kParamGain2", -15, 15, [](double v) { return v; });
    else if (d == "filter_fx_cutoff") {
      const int slot = vitalFxSlot[5], p = fxParamIndex(FxFilter, "kParamFreq");
      if (slot >= 0 && p >= 0) dmOut.param = fxP(slot, X_P0 + p), dmOut.lo = 8, dmOut.hi = 136, dmOut.knob = [](double v) { return std::clamp(v / 136.9282, 0.0, 1.0); };
    } else if (d == "filter_fx_resonance") dmOut = fxDest(5, FxFilter, "kParamReso", 0, 1, pct);
    else if (d == "filter_fx_mix") dmOut = fxDest(5, FxFilter, "kParamWet", 0, 1, pct);
    else if (d == "flanger_dry_wet") dmOut = fxDest(6, FxFlanger, "kParamWet", 0, 0.5, pct);
    else if (d == "flanger_mod_depth") dmOut = fxDest(6, FxFlanger, "kParamDepth", 0, 1, pct);
    else if (d == "flanger_feedback") dmOut = fxDest(6, FxFlanger, "kParamFeedback", -1, 1, mag100);
    else if (d == "phaser_dry_wet") dmOut = fxDest(7, FxPhaser, "kParamWet", 0, 1, pct);
    else if (d == "phaser_center") dmOut = fxDest(7, FxPhaser, "kParamFreq", 8, 136, [=](double v) { return std::clamp(midiHz(v), 20.0, 18000.0); });
    else if (d == "phaser_feedback") dmOut = fxDest(7, FxPhaser, "kParamFeedback", 0, 1, pct);
    else if (d == "reverb_dry_wet") dmOut = fxDest(8, FxReverb, "kParamWet", 0, 1, pct);
    else if (d == "reverb_size") dmOut = fxDest(8, FxReverb, "kParamSize", 0, 1, pct);
    else if (d == "reverb_decay_time") dmOut = fxDest(8, FxReverb, "kParamFeedback", -6, 6, [](double v) { return std::clamp((v + 4.0) / 8.0, 0.0, 1.0) * 100.0; });
    else if (d == "volume") {
      dmOut.param = G_MasterVol, dmOut.lo = 0, dmOut.hi = 7399.4404;
      dmOut.knob = [](double v) {
        const double db = vitalVolumeDb(v);
        const double g = db <= -80.0 ? 0.0 : std::pow(10.0, db / 20.0) * kVitalOutputTrim;
        return std::clamp(std::sqrt(g / 1.41253754), 0.0, 1.0);
      };
    } else if (d == "voice_tune") dmOut = lin(G_MasterTune, -1, 1, 100, 0);
    else if (d == "voice_transpose") dmOut = lin(G_Transpose, -48, 48, 1, 0);
    else if (d == "portamento_time") {
      dmOut.param = G_PortaTime, dmOut.lo = -10, dmOut.hi = 4;
      dmOut.knob = [](double v) { return v <= -9.99 ? 0.0 : portaTimeInv(vitalExp2(v)); };
    }
    return dmOut.param >= 0;
  };
  // Vital's default for a destination missing from the document (only what the maps above read)
  auto storedValue = [&](const std::string& name) {
    static const std::map<std::string, double> kDefaults = {
        {"volume", 5473.0404}, {"portamento_time", -10.0}, {"chorus_dry_wet", 0.5}, {"chorus_mod_depth", 0.5}, {"chorus_feedback", 0.4},
        {"delay_dry_wet", 0.3334}, {"delay_feedback", 0.5}, {"delay_filter_cutoff", 60.0}, {"distortion_filter_cutoff", 80.0},
        {"flanger_dry_wet", 0.5}, {"flanger_mod_depth", 0.5}, {"flanger_feedback", 0.5}, {"phaser_dry_wet", 1.0}, {"phaser_center", 80.0},
        {"phaser_feedback", 0.5}, {"reverb_dry_wet", 0.25}, {"reverb_size", 0.5}, {"compressor_mix", 1.0}, {"distortion_mix", 1.0},
        {"filter_fx_cutoff", 60.0}, {"filter_fx_resonance", 0.5}, {"filter_fx_mix", 1.0}};
    auto it = kDefaults.find(name);
    double def = it != kDefaults.end() ? it->second : 0.0;
    const auto ends = [&](const char* suf) { return name.size() >= std::strlen(suf) && name.compare(name.size() - std::strlen(suf), std::string::npos, suf) == 0; };
    if (ends("_level")) def = 0.70710678;
    else if (ends("_cutoff")) def = 60.0;
    else if (ends("_resonance")) def = 0.5;
    else if (ends("_attack")) def = 0.1495;
    else if (ends("_decay")) def = 1.0;
    else if (ends("_release")) def = 0.5476;
    else if (ends("_sustain") || ends("_mix") || ends("_stereo_spread")) def = 1.0;
    else if (ends("_unison_detune")) def = 4.472135955;
    else if (ends("_unison_blend")) def = 0.8;
    else if (ends("_phase") && name.rfind("osc_", 0) == 0) def = 0.5;
    else if (ends("_frequency") && name.rfind("lfo_", 0) == 0) def = 1.0;
    else if (ends("_tempo")) def = 7.0;
    else if (ends("_formant_x") || ends("_formant_y") || ends("_distortion_amount") || ends("_spectral_morph_amount") || ends("_distortion_phase")) def = 0.5;
    else if (ends("_blend_transpose")) def = 42.0;
    return jnumStr(S, name, def);
  };
  // the knob change a Vital amount makes (unipolar: base -> base + a R; bipolar: base -/+ a R / 2)
  auto knobAmount = [](const DestMap& dm, double base, double a, bool bipolar) {
    const double R = dm.hi - dm.lo;
    auto at = [&](double v) { return dm.knob(dm.linear ? v : gl::clampSafe(v, dm.lo, dm.hi)); };
    const double lo = bipolar ? base - 0.5 * a * R : base, hi = bipolar ? base + 0.5 * a * R : base + a * R;
    double k = at(hi) - at(lo);
    // at the end of the range (e.g. a level at 1 pushed up): the slope of the side that can move
    const double want = std::fabs(a) * R, got = std::fabs(gl::clampSafe(hi, dm.lo, dm.hi) - gl::clampSafe(lo, dm.lo, dm.hi));
    if (want > 1e-9 && got < 0.5 * want) {
      const double lo2 = bipolar ? lo : base - a * R, hi2 = bipolar ? hi : base;
      const double k2 = at(hi2) - at(lo2);
      if (std::fabs(k2) > std::fabs(k)) k = k2;
    }
    return std::clamp(k, -1.0, 1.0);
  };

  if (const Json* mods = S.find("modulations"); mods && mods->is(Json::Type::Array)) {
    int slot = 0;
    int slotOfVital[kMaxVitalMods];
    double scaleOfVital[kMaxVitalMods];
    std::fill(slotOfVital, slotOfVital + kMaxVitalMods, -1);
    std::fill(scaleOfVital, scaleOfVital + kMaxVitalMods, 1.0);
    std::vector<std::pair<int, int>> amountRoutes;  // (Plasma slot, Vital connection it modulates)
    for (size_t i = 0; i < mods->array.size() && i < static_cast<size_t>(kMaxVitalMods); ++i) {
      const Json& md = mods->array[i];
      if (!md.is(Json::Type::Object)) continue;
      const std::string srcName = md.text("source");
      const std::string dstName = md.text("destination");
      if (srcName.empty() || dstName.empty()) continue;
      if (slot >= kModSlots) {
        ++rep.skipped;
        continue;
      }
      const std::string mpfx = "modulation_" + std::to_string(i + 1) + "_";
      const double amt = std::clamp(jnumStr(S, mpfx + "amount", 0.0), -1.0, 1.0);
      const bool bipolar = jnumStr(S, mpfx + "bipolar", 0.0) >= 0.5;
      const bool bypass = jnumStr(S, mpfx + "bypass", 0.0) >= 0.5;
      const double power = std::clamp(jnumStr(S, mpfx + "power", 0.0), -10.0, 10.0);
      const bool stereo = jnumStr(S, mpfx + "stereo", 0.0) >= 0.5;

      int pSrc = SrcNone, vSrc = 0;
      DestMap dm;
      int amountOf = -1;
      if (dstName.rfind("modulation_", 0) == 0 && dstName.size() > 18 && dstName.compare(dstName.size() - 7, 7, "_amount") == 0) {
        amountOf = std::atoi(dstName.c_str() + 11) - 1;
        if (amountOf < 0 || amountOf >= kMaxVitalMods) amountOf = -1;
      }
      if (!mapVitalSource(srcName, pSrc, vSrc) || (amountOf < 0 && !mapVitalDest(dstName, dm))) {
        ++rep.skipped;
        if (rep.skipped <= 12) m.openMissing.push_back("modulation " + srcName + " -> " + dstName);
        continue;
      }
      double plasmaAmt = amt;
      if (amountOf >= 0) {
        amountRoutes.push_back({slot, amountOf});
        setP(modP(slot, M_Dest), 0);
      } else if (dm.ext > 0) {
        setP(modP(slot, M_Dest), dm.param + 1);
        plasmaAmt = amt;  // the extension takes the offset in Vital's units (x span below)
      } else {
        setP(modP(slot, M_Dest), dm.param + 1);
        plasmaAmt = knobAmount(dm, storedValue(dstName), amt, bipolar);
      }
      slotOfVital[i] = slot;
      scaleOfVital[i] = std::fabs(amt) > 1e-6 ? plasmaAmt / amt : (dm.ext > 0 || amountOf >= 0 ? 1.0 : knobAmount(dm, storedValue(dstName), 0.25, bipolar) / 0.25);
      setP(modP(slot, M_Source), pSrc);
      setP(modP(slot, M_Amount), plasmaAmt);
      setP(modP(slot, M_Bipolar), bipolar ? 1.0 : 0.0);
      setP(modP(slot, M_Bypass), bypass ? 1.0 : 0.0);
      setP(modP(slot, M_Out), 1.0);
      setP(modP(slot, M_Curve), std::clamp(-power / 10.0, -1.0, 1.0));

      VitalModExt& vm = m.vital.mod[static_cast<size_t>(slot)];
      vm.power = static_cast<float>(power);
      vm.stereo = stereo;
      vm.vitalSrc = vSrc;
      vm.vitalDest = dm.ext;
      vm.vitalSpan = static_cast<float>(dm.ext > 0 ? dm.hi - dm.lo : 1.0);

      if (const Json* lm = md.find("line_mapping"); lm && lm->is(Json::Type::Object)) {
        Curve c;
        if (decodeLineGenerator(*lm, c)) m.modCurve[static_cast<size_t>(slot)] = std::move(c);
      }
      ++slot;
    }
    // routes into another connection's amount: Vital's amount spans -1..1 (2 units); the target
    // slot's Plasma amount is its Vital amount x its scale, and M_Amount's knob spans 2 units too
    for (const auto& ar : amountRoutes) {
      const int target = slotOfVital[ar.second];
      if (target < 0) {
        setP(modP(ar.first, M_Bypass), 1.0);
        continue;
      }
      setP(modP(ar.first, M_Dest), modP(target, M_Amount) + 1);
      const double a = out.params[static_cast<size_t>(modP(ar.first, M_Amount))];
      setP(modP(ar.first, M_Amount), std::clamp(a * scaleOfVital[ar.second], -1.0, 1.0));
    }
  }

  m.openFormat = "Vital preset";
  out.data = modelToData(m);
  normalizePluginState(out);
  rep.format = "Vital preset";
  rep.presetName = m.presetName;
  rep.author = m.author;
  rep.ok = true;
  return true;
}

bool peekVitalMetadataBytes(const uint8_t* data, size_t len, std::string& name, std::string& style, std::string& author) {
  name.clear(), style.clear(), author.clear();
  if (!data || len < 2) return false;
  // Fast scan of the top-level fields before "settings" (Vital writes author/comments/preset_style/preset_name at top).
  const size_t scanLen = std::min<size_t>(len, 4096);
  const std::string head(reinterpret_cast<const char*>(data), scanLen);
  auto extractStr = [&](const char* key) -> std::string {
    const std::string pat = std::string("\"") + key + "\"";
    const size_t k = head.find(pat);
    if (k == std::string::npos) return "";
    size_t p = head.find(':', k + pat.size());
    if (p == std::string::npos) return "";
    ++p;
    while (p < head.size() && std::isspace(static_cast<unsigned char>(head[p]))) ++p;
    if (p >= head.size() || head[p] != '"') return "";
    ++p;
    std::string out;
    while (p < head.size() && head[p] != '"') {
      if (head[p] == '\\' && p + 1 < head.size()) {
        ++p;
        out += head[p++];
      } else {
        out += head[p++];
      }
    }
    return out;
  };
  name = extractStr("preset_name");
  style = extractStr("preset_style");
  author = extractStr("author");
  return !name.empty() || !style.empty() || !author.empty();
}

bool peekVitalMetadata(const std::string& path, std::string& name, std::string& style, std::string& author) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) return false;
  char buf[4096];
  f.read(buf, sizeof buf);
  const std::streamsize got = f.gcount();
  if (got <= 0) return false;
  return peekVitalMetadataBytes(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(got), name, style, author);
}

bool isVitalRootPath(const std::string& root) {
  std::error_code ec;
  const fs::path p = fs::u8path(root);
  const std::string ext = lowerStr(p.extension().u8string());
  if (ext == ".vitalbank") return true;
  const std::string leaf = lowerStr(p.filename().u8string());
  if (leaf.find("vital") != std::string::npos) return true;
  if (fs::is_directory(p / "Factory" / "Presets", ec) || fs::is_directory(p / "User" / "Presets", ec)) return true;
  for (const auto& vr : defaultVitalRoots())
    if (vr == root) return true;
  return false;
}

std::vector<std::string> vitalTableDirs(const std::vector<std::string>& roots) {
  std::vector<std::string> out;
  std::error_code ec;
  auto pushIfDir = [&](const fs::path& d) {
    if (fs::is_directory(d, ec)) {
      const std::string s = d.u8string();
      if (std::find(out.begin(), out.end(), s) == out.end()) out.push_back(s);
    }
  };
  for (const auto& r : roots) {
    const fs::path base = fs::u8path(r);
    if (!fs::is_directory(base, ec)) continue;
    pushIfDir(base / "Wavetables");
    for (const auto& e : fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
      if (e.is_directory(ec)) pushIfDir(e.path() / "Wavetables");
    }
  }
  return out;
}

}  // namespace vital

// ------------------------------------------------------------------ Public Vital Entry Points
bool importVitalBytes(const std::vector<uint8_t>& bytes, const std::string& fileName, PluginState& out, ImportReport& rep) {
  rep = ImportReport{};
  if (bytes.empty()) {
    rep.error = "the file is empty";
    return false;
  }
  const std::string text(bytes.begin(), bytes.end());
  Json root;
  if (!jsonParse(text, root) || !root.is(Json::Type::Object)) {
    rep.error = "invalid Vital JSON";
    return false;
  }
  if (!vital::isVitalPresetJson(root)) {
    rep.error = "not a Vital preset";
    return false;
  }
  return vital::importVitalJson(root, fs::u8path(fileName).stem().u8string(), out, rep);
}

static constexpr size_t kMostPresetBytes = size_t{128} << 20;  // of a preset file, and of a preset in a bank

bool importVitalPreset(const std::string& path, PluginState& out, ImportReport& rep) {
  rep = ImportReport{};
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) {
    rep.error = "cannot open the file";
    return false;
  }
  std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (bytes.empty()) {
    rep.error = "the file is empty";
    return false;
  }
  if (bytes.size() > kMostPresetBytes) {
    rep.error = "the file is too large";
    return false;
  }
  return importVitalBytes(bytes, fs::u8path(path).filename().u8string(), out, rep);
}

std::vector<std::string> listVitalBankPresets(const std::string& bankPath) {
  std::vector<std::string> out;
  std::vector<ZipEntry> entries;
  if (!readZipDirectory(bankPath, entries)) return out;
  for (const auto& e : entries) {
    if (e.dir() || e.encrypted || !isSafeZipPath(e.name)) continue;
    const std::string low = lowerStr(e.name);
    if (low.size() > 6 && low.compare(low.size() - 6, 6, ".vital") == 0) out.push_back(e.name);
  }
  std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return naturalCompare(a, b) < 0; });
  return out;
}

bool importVitalBankEntry(const std::string& bankPath, const std::string& entryName, PluginState& out, ImportReport& rep) {
  rep = ImportReport{};
  if (!isSafeZipPath(entryName)) {
    rep.error = "invalid bank entry path";
    return false;
  }
  std::vector<ZipEntry> entries;
  std::string zerr;
  if (!readZipDirectory(bankPath, entries, &zerr)) {
    rep.error = zerr.empty() ? "damaged Vital bank archive" : zerr;
    return false;
  }
  for (const auto& e : entries) {
    if (e.name == entryName && !e.dir() && !e.encrypted) {
      std::vector<uint8_t> bytes;
      if (!readZipEntry(bankPath, e, bytes, &zerr, kMostPresetBytes)) {
        rep.error = zerr.empty() ? "could not read entry from Vital bank" : zerr;
        return false;
      }
      return importVitalBytes(bytes, fs::u8path(entryName).filename().u8string(), out, rep);
    }
  }
  rep.error = "preset not found in Vital bank";
  return false;
}

std::shared_ptr<const Table> loadVitalTableFile(const std::string& path, std::string* err) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) {
    if (err) *err = "cannot open wavetable file";
    return nullptr;
  }
  const std::string txt((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  Json j;
  if (!jsonParse(txt, j) || !j.is(Json::Type::Object)) {
    if (err) *err = "invalid .vitaltable JSON";
    return nullptr;
  }
  std::vector<std::vector<float>> frames;
  std::string name;
  if (!vital::compileWavetable(j, frames, name)) {
    if (err) *err = "could not compile .vitaltable";
    return nullptr;
  }
  if (name.empty()) name = fs::u8path(path).stem().u8string();
  return tableFromFrames(frames, name);
}

bool loadVitalLfoFile(const std::string& path, LfoData& out, std::vector<float>* powers, bool* smooth) {
  std::ifstream f(fs::u8path(path), std::ios::binary);
  if (!f) return false;
  const std::string txt((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  Json j;
  if (!jsonParse(txt, j) || !j.is(Json::Type::Object)) return false;
  out = LfoData{};
  if (!vital::decodeLineGenerator(j, out.pts, powers, smooth)) return false;
  out.name = j.text("name", fs::u8path(path).stem().u8string());
  return true;
}

// ------------------------------------------------------------------ Default Vital Root Discovery
std::vector<std::string> vitalRootCandidates() {
  std::vector<std::string> c;
  auto pushUnique = [&](const std::string& p) {
    if (!p.empty() && std::find(c.begin(), c.end(), p) == c.end()) c.push_back(p);
  };
  // Priority 0: explicit deterministic override (CI / tests / power users)
  if (const char* env = std::getenv("GL_PLASMA_VITAL_ROOTS"); env && *env) {
    const std::string s = env;
    size_t s0 = 0;
    while (s0 <= s.size()) {
      size_t s1 = s.find(';', s0);
      if (s1 == std::string::npos) s1 = s.size();
      if (s1 > s0) pushUnique(s.substr(s0, s1 - s0));
      s0 = s1 + 1;
    }
    return c;
  }
  const char* homeVar = platform::homeEnv();
  const std::string home = homeVar ? homeVar : "";
#if defined(_WIN32)
  if (const char* ad = std::getenv("APPDATA"); ad && *ad)
    pushUnique(readVitalConfigDataDir(fs::u8path(ad) / "vital" / "Vital.config"));
  if (const char* up = std::getenv("USERPROFILE"); up && *up)
    pushUnique(std::string(up) + "\\Documents\\Vital");
  if (const char* pd = std::getenv("PROGRAMDATA"); pd && *pd)
    pushUnique(std::string(pd) + "\\Vital");
  if (const char* la = std::getenv("LOCALAPPDATA"); la && *la)
    pushUnique(std::string(la) + "\\Vital");
#elif defined(__APPLE__)
  if (!home.empty()) {
    pushUnique(readVitalConfigDataDir(fs::u8path(home) / "Library" / "Application Support" / "vital" / "Vital.config"));
    pushUnique(home + "/Music/Vital");
    pushUnique(home + "/Library/Application Support/Vital");
  }
  pushUnique("/Library/Application Support/Vital");
  pushUnique("/Library/Audio/Presets/Vital");
#else
  if (const char* xdgCfg = std::getenv("XDG_CONFIG_HOME"); xdgCfg && *xdgCfg)
    pushUnique(readVitalConfigDataDir(fs::u8path(xdgCfg) / "vital" / "Vital.config"));
  if (const char* xdgData = std::getenv("XDG_DATA_HOME"); xdgData && *xdgData) {
    pushUnique(readVitalConfigDataDir(fs::u8path(xdgData) / "vital" / "Vital.config"));
    pushUnique(std::string(xdgData) + "/vital");
  }
  if (!home.empty()) {
    pushUnique(readVitalConfigDataDir(fs::u8path(home) / ".local" / "share" / "vital" / "Vital.config"));
    pushUnique(home + "/.local/share/vital");
    pushUnique(home + "/Vital");
    std::string wine = home + "/.wine";
    if (const char* wp = std::getenv("WINEPREFIX"); wp && *wp) wine = wp;
    std::error_code ec;
    const fs::path users = fs::path(wine) / "drive_c" / "users";
    if (fs::is_directory(users, ec))
      for (const auto& u : fs::directory_iterator(users, fs::directory_options::skip_permission_denied, ec))
        pushUnique((u.path() / "Documents" / "Vital").string());
  }
#endif
  return c;
}

std::vector<std::string> defaultVitalRoots() {
  // Keep Serum-only isolated tests (GL_PLASMA_SERUM_ROOTS set without GL_PLASMA_VITAL_ROOTS) deterministic.
  const char* serumEnv = std::getenv("GL_PLASMA_SERUM_ROOTS");
  const char* vitalEnv = std::getenv("GL_PLASMA_VITAL_ROOTS");
  if (serumEnv && *serumEnv && (!vitalEnv || !*vitalEnv)) return {};
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& p : vitalRootCandidates())
    if (fs::is_directory(fs::u8path(p), ec) && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
  return out;
}

void setExtraVitalBanks(const std::vector<std::string>& bankFiles) {
  std::lock_guard<std::mutex> lk(vitalBanksMu());
  vitalBanksStore() = bankFiles;
}

std::vector<std::string> extraVitalBanks() {
  std::lock_guard<std::mutex> lk(vitalBanksMu());
  return vitalBanksStore();
}

}  // namespace gl::packs::plasma
