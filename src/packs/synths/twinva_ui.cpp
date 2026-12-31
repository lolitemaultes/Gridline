// Gridline — "synths" pack, J-22: Twin VA editor (gl.twinva), 1000 × 808 design.
//   title band; the live output;
//   voice (unison, polyphony, octaver, mono, held glide, constant-time glide over detune, spread, glide,
//     transpose, fine, gain: six columns shared by the switch row and the knob row);
//   wheel and bend, LFO (its wave drawn), the modulation envelope and the amplifier envelope (both drawn
//     by the engine's envelope: linear attack, decay to -40 dB and release to -60 dB over the set times);
//   oscillators (A and B cycles drawn with their widths and B's pitch), filter (the response of the two
//     cascaded state-variable stages the engine runs), arpeggiator (the order it plays a held triad);
//   delay, chorus and the 16-step gate;
//   the audition keyboard.
// Every card row has one height: a switch row, a graph row and a knob row on shared baselines.
// Read-outs follow the laws in twinva_dsp.cpp and va_voice.h.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include "b16_ui.h"
#include "va.h"
#include "va_ui.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::synths {

namespace {

using namespace va;

constexpr float kW = 1000.0f, kH = 808.0f;
constexpr const char* kType = "gl.twinva";

double pv(const PluginState& st, int k, double def = 0.0) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? static_cast<double>(st.params[static_cast<size_t>(k)]) : def;
}
double p01(const PluginState& st, int k, double def = 0.0) { return std::clamp(pv(st, k, def), 0.0, 1.0); }
bool bv(const PluginState& st, int k) { return pv(st, k) >= 0.5; }

// Laws (twinva_dsp.cpp, va_voice.h).
double quartS(double v, double span, double lo, double hi) {
  v = std::clamp(v, 0.0, 1.0);
  return gl::clampSafe(v * v * v * v * span + lo, lo, hi) / 1000.0;
}
double egTime(double v) { return quartS(v, 49995, 5, 50000); }
double ampA(double v) { return quartS(v, 4999, 1, 5000); }
double ampD(double v) { return quartS(v, 19999, 1, 20000); }
double ampR(double v) { return quartS(v, 9985, 15, 10000); }
double cutHz(double v) { return 16.0 * std::pow(1250.0, std::clamp(v, 0.0, 1.0)); }
double lfoHz(double v) {
  v = std::clamp(v, 0.0, 1.0);
  return std::min(30.0, v * v * v * v * v * 30.0);
}
const char* const kStepNames[7] = {"1/16", "1/8", "1/4", "1/32", "3/16", "3/8", "1/2"};
const char* const kLfoSyncNames[11] = {"free", "1/16", "1/8", "3/16", "1/4", "3/8", "1/2", "3/4", "1/1", "2/1", "4/1"};

std::string fmtInt1(double v) { return std::to_string(std::clamp(static_cast<int>(std::lround(v)), 0, 99) + 1); }
std::string fmtBip(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%+d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}
std::string fmtHz(double hz) {
  char b[24];
  if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else if (hz >= 10.0) std::snprintf(b, sizeof b, "%.0f Hz", hz);
  else std::snprintf(b, sizeof b, "%.2f Hz", hz);
  return b;
}

// The engine's envelope (va_fx.h Env): linear attack, decay towards the sustain with -40 dB over the decay
// time, release with -60 dB over the release time; the key held for `hold` seconds.
void envCurve(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, double a, double d, double s, double r, ImU32 col) {
  const auto& C = cv.c;
  const double hold = std::max(0.05, (a + d) * 0.35), relAt = a + d + hold, span = std::max(0.02, relAt + r);
  // K-539: the curve's peak under the time tag's line (a held sustain ran through "27.82 s")
  const float padX = cv.d(6.0f), padT = cv.d(3.0f) + cv.font(9.0f) + cv.d(3.0f), padB = cv.d(5.0f);
  const float x0 = p0.x + padX, x1 = p1.x - padX, y0 = p0.y + padT, y1 = p1.y - padB;
  constexpr int N = 140;
  ImVec2 pts[N + 1];
  const double atRel = s + (1.0 - s) * std::exp(-4.6 * (relAt - a) / std::max(1e-4, d));
  for (int i = 0; i <= N; ++i) {
    const double t = span * i / N;
    double v;
    if (t < a) v = a > 0 ? t / a : 1.0;
    else if (t < relAt) v = s + (1.0 - s) * std::exp(-4.6 * (t - a) / std::max(1e-4, d));
    else v = atRel * std::exp(-6.9 * (t - relAt) / std::max(1e-4, r));
    pts[i] = ImVec2(x0 + (x1 - x0) * static_cast<float>(i) / N, y1 - static_cast<float>(std::clamp(v, 0.0, 1.0)) * (y1 - y0));
  }
  const float kx = x0 + (x1 - x0) * static_cast<float>(relAt / span);
  dusk::dashedLine(cv.dl, ImVec2(kx, y0), ImVec2(kx, y1), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  dusk::fillUnder(cv.dl, pts, N + 1, y1, col, 0.20f, 0.0f, y0);
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.6f), C.dark);
  char b[24];
  std::snprintf(b, sizeof b, "%s", b16::secs(span).c_str());
  duskx::tag(cv, (p1.x - cv.o.x) / cv.s - 6.0f, (p0.y - cv.o.y) / cv.s + 3.0f, b, C.textFaint, true);
}

// The LFO's wave over two cycles (twinva_dsp.cpp lfoWave); random as held steps.
void lfoCurve(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, int shape, ImU32 col) {
  const auto& C = cv.c;
  const float padX = cv.d(6.0f), cy = (p0.y + p1.y) * 0.5f, amp = (p1.y - p0.y) * 0.38f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 160;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = 2.0 * i / N, p = u - std::floor(u);
    const uint32_t cyc = static_cast<uint32_t>(std::floor(std::min(u, 1.999)));
    double v;
    switch (shape) {
      case TlSaw: v = 1.0 - 2.0 * p; break;
      case TlPulse: v = p < 0.5 ? 1.0 : -1.0; break;
      case TlSine: v = std::sin(dsp::kTwoPi * p); break;
      case TlRandom: v = cyc == 0 ? 0.55 : -0.35; break;
      default: v = p < 0.25 ? 4 * p : p < 0.75 ? 2 - 4 * p : 4 * p - 4; break;
    }
    pts[i] = ImVec2(p0.x + padX + (p1.x - p0.x - 2 * padX) * static_cast<float>(i) / N, cy - static_cast<float>(v) * amp);
  }
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.5f), C.dark);
}

// One oscillator's cycle: saw or pulse at the engine's duty (0.5 w, 0.02..0.5).
double oscAt(bool pulse, double duty, double ph) {
  ph -= std::floor(ph);
  return pulse ? (ph < duty ? 1.0 : -1.0) : 1.0 - 2.0 * ph;
}

// The two cascaded state-variable stages of twinva_dsp.cpp at the cutoff and resonance (k = 2 - 1.98 r for
// 0.97 r and 0.6 r): low pass x low pass, the first stage's band or high output; bilinear, so the analog
// prototype at the prewarped frequency is exact.
double svfMag(int mode, double hz, double fc, double reso, double sr) {
  const double g = std::tan(dsp::kPi * std::min(fc, sr * 0.49) / sr), w = std::tan(dsp::kPi * std::min(hz, sr * 0.499) / sr) / g;
  const std::complex<double> s(0.0, w);
  auto den = [&](double r) { return s * s + (2.0 - 1.98 * std::clamp(r, 0.0, 1.0)) * s + 1.0; };
  const std::complex<double> d1 = den(reso * 0.97), d2 = den(reso * 0.6);
  if (mode == TfLow) return std::abs(1.0 / d1 * (1.0 / d2));
  if (mode == TfBand) return std::abs(s / d1);
  return std::abs(s * s / d1);
}

}  // namespace

static void drawTwinVaEditorB16(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  const ImU32 colVoice = C.hot, colWheel = theme::litRole(theme::role::kGraph), colLfo = theme::litRole(theme::role::kLfo[0]),
              colEnv = theme::litRole(theme::role::kStamp), colAmp = theme::litRole(theme::role::kPlay), colOsc = C.hot,
              colFlt = theme::litRole(theme::role::kMute), colArp = theme::litRole(theme::role::kLfo[1]),
              colDly = theme::litRole(theme::role::kGraph), colCho = theme::litRole(theme::role::kLfo[3]), colGate = C.hot;
  duskx::titleBand(a, cv, kType, 0, 0, kW);
  // Card rows: caption at +9, switch row at +26 (24 tall), graph row at +58 (44 tall), knobs at +58 or +110.
  constexpr float kd = 30;
  auto knobRow = [&](float x, float w, float y, const int* ps, const char* const* ls, int n, ImU32 col,
                     const std::function<std::string(int, double)>& f) {
    const float cell = (w - 20.0f) / static_cast<float>(n);
    for (int i = 0; i < n; ++i) {
      const int p = ps[i];
      duskx::knobCompact(a, t, cv, p, x + 10.0f + cell * (static_cast<float>(i) + 0.5f), y, kd, ls[i], std::min(cell - 4.0f, 96.0f), col, false, false,
                         [&f, p](double v) { return f(p, v); });
    }
  };
  auto rd = [&](int p, double v) -> std::string {
    char b[32];
    switch (p) {
      case TwUniDetune: std::snprintf(b, sizeof b, "%d ct", static_cast<int>(std::lround(v * 50.0))); return b;
      case TwGlide: return b16::secs(2.0 * v * v);
      case TwTranspose: std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::floor(v + 1e-4))); return b;
      case TwFine: std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround(v))); return b;
      case TwGain: std::snprintf(b, sizeof b, "%+.1f dB", v); return b;
      case TwBendRange: std::snprintf(b, sizeof b, "%s st", fmtInt1(v).c_str()); return b;
      case TwMwAmt:
      case TwLfoAmt:
      case TwEgAmt: return fmtBip(v);
      case TwLfoRate: return fmtHz(lfoHz(v));
      case TwLfoSync: return kLfoSyncNames[std::clamp(static_cast<int>(std::lround(v)), 0, 10)];
      case TwEgA:
      case TwEgD:
      case TwEgR: return b16::secs(egTime(v));
      case TwAmpA: return b16::secs(ampA(v));
      case TwAmpD: return b16::secs(ampD(v));
      case TwAmpR: return b16::secs(ampR(v));
      case TwAPw:
      case TwBPw: std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(std::clamp(0.5 * v, 0.02, 0.5) * 100.0))); return b;
      case TwBPitch: std::snprintf(b, sizeof b, "%+d st", static_cast<int>(v)); return b;
      case TwBDetune: std::snprintf(b, sizeof b, "%d ct", static_cast<int>(std::lround(v))); return b;
      case TwCutoff: return fmtHz(cutHz(v));
      case TwArpSync:
      case TwGateSync: return kStepNames[std::clamp(static_cast<int>(std::lround(v)), 0, 6)];
      case TwDlyL:
      case TwDlyR: std::snprintf(b, sizeof b, "%d/16", static_cast<int>(std::floor(std::clamp(v, 0.0, 1.0) * 7.0)) + 1); return b;
      case TwChoRate: return fmtHz(std::clamp(v, 0.0, 1.0) * 5.0 + 0.1);
      default: return b16::pct0(v);
    }
  };

  // ---- live output (y 44..100)
  dusk::card(cv, 12, 44, kW - 24, 56);
  {
    auto [w0, w1] = dusk::well(cv, 20, 50, kW - 40, 44);
    duskx::outputScope(a, t, cv, w0, w1, colVoice, true);
  }

  // ---- voice (y 108..228): six columns for the switch row and the knob row
  {
    const float x = 12, y = 108, w = kW - 24;
    b16::block(cv, x, y, w, 120, colVoice, "VOICE");
    const float col = (w - 20.0f) / 6.0f;
    auto cx = [&](int i) { return x + 10.0f + col * static_cast<float>(i); };
    duskx::valueBarCompact(a, t, cv, TwUnison, cx(0) + 4, y + 26, col - 8, 24, "Unison", colVoice, 10.0f, fmtInt1);
    duskx::valueBarCompact(a, t, cv, TwPoly, cx(1) + 4, y + 26, col - 8, 24, "Voices", colVoice, 10.0f, fmtInt1);  // K-570 f: not "Poly" beside Poly | Mono
    duskx::toggleTone(a, t, cv, TwOctaver, cx(2) + 4, y + 26, col - 8, 24, "Octaver", true, colVoice, 10.0f);
    dusk::voiceModeBar(a, t, cv, TwMono, -1, cx(3) + 4, y + 26, col - 8, 24, colVoice, 10.0f);  // K-544 (user 12-18): Poly | Mono, one joined bar
    duskx::toggleTone(a, t, cv, TwGlideHeld, cx(4) + 4, y + 26, col - 8, 24, "Glide held notes", true, colVoice, 10.0f);
    duskx::toggleTone(a, t, cv, TwGlideStatic, cx(5) + 4, y + 26, col - 8, 24, "Glide fixed time", true, colVoice, 10.0f);
    static const int ps[6] = {TwUniDetune, TwUniPan, TwGlide, TwTranspose, TwFine, TwGain};
    static const char* ls[6] = {"Detune", "Spread", "Glide", "Transpose", "Fine", "Gain"};
    knobRow(x, w, y + 58, ps, ls, 6, colVoice, rd);
  }

  // ---- modulation row (y 236..408)
  {
    constexpr float y = 236, h = 172;
    {  // wheel and bend
      const float x = 12, w = 210;
      b16::block(cv, x, y, w, h, colWheel, "WHEEL & BEND");
      duskx::comboFieldCompact(a, t, cv, TwMwDest, x + 10, y + 26, w - 20, 24, "Wheel to", 0, 10.0f);
      duskx::valueBarCompact(a, t, cv, TwModWheel, x + 10, y + 68, w - 20, 24, "Mod wheel", colWheel, 10.0f, b16::pct0);
      static const int ps[2] = {TwMwAmt, TwBendRange};
      static const char* ls[2] = {"Amount", "Bend range"};
      knobRow(x, w, y + 110, ps, ls, 2, colWheel, rd);
    }
    {  // LFO
      const float x = 230, w = 238;
      b16::block(cv, x, y, w, h, colLfo, "LFO");
      const float third = (w - 20.0f - 12.0f) / 3.0f;  // K-544: the two boxes 4 px apart (a field grid), Retrig 8 px after
      duskx::comboFieldCompact(a, t, cv, TwLfoDest, x + 10, y + 26, third, 24, nullptr, 0, 10.0f);
      duskx::comboFieldCompact(a, t, cv, TwLfoShape, x + 14 + third, y + 26, third, 24, nullptr, 0, 10.0f);
      duskx::toggleTone(a, t, cv, TwLfoRetrig, x + 22 + 2 * third, y + 26, third, 24, "Retrig", false, colLfo, 10.0f);  // K-542: worded face (cut beside a pair)
      auto [w0, w1] = dusk::well(cv, x + 10, y + 58, w - 20, 44);
      lfoCurve(cv, w0, w1, std::clamp(static_cast<int>(std::lround(pv(st, TwLfoShape, 2))), 0, TlShapeCount - 1), colLfo);
      static const int ps[3] = {TwLfoAmt, TwLfoRate, TwLfoSync};
      static const char* ls[3] = {"Amount", "Rate", "Sync"};
      const bool synced = std::lround(pv(st, TwLfoSync)) > 0;
      const float cell = (w - 20.0f) / 3.0f;
      for (int i = 0; i < 3; ++i) {
        const int p = ps[i];
        duskx::knobCompact(a, t, cv, p, x + 10.0f + cell * (static_cast<float>(i) + 0.5f), y + 110, kd, ls[i], cell - 4.0f, colLfo, false,
                           p == TwLfoRate && synced, [&rd, p](double v) { return rd(p, v); });
      }
    }
    {  // modulation envelope
      const float x = 476, w = 290;
      b16::block(cv, x, y, w, h, colEnv, "MOD ENVELOPE");
      duskx::comboFieldCompact(a, t, cv, TwEgDest, x + 10, y + 26, w - 20, 24, "Target", 0, 10.0f);
      auto [w0, w1] = dusk::well(cv, x + 10, y + 58, w - 20, 44);
      envCurve(cv, w0, w1, egTime(p01(st, TwEgA)), egTime(p01(st, TwEgD, 1)), p01(st, TwEgS, 1), egTime(p01(st, TwEgR, 1)), colEnv);
      static const int ps[5] = {TwEgAmt, TwEgA, TwEgD, TwEgS, TwEgR};
      static const char* ls[5] = {"Amount", "Attack", "Decay", "Sustain", "Release"};
      knobRow(x, w, y + 110, ps, ls, 5, colEnv, rd);
    }
    {  // amplifier envelope
      const float x = 774, w = 214;
      b16::block(cv, x, y, w, h, colAmp, "AMP ENVELOPE");
      auto [w0, w1] = dusk::well(cv, x + 10, y + 26, w - 20, 76);
      envCurve(cv, w0, w1, ampA(p01(st, TwAmpA)), ampD(p01(st, TwAmpD, 1)), p01(st, TwAmpS, 1), ampR(p01(st, TwAmpR)), colAmp);
      static const int ps[4] = {TwAmpA, TwAmpD, TwAmpS, TwAmpR};
      static const char* ls[4] = {"Attack", "Decay", "Sustain", "Release"};
      knobRow(x, w, y + 110, ps, ls, 4, colAmp, rd);
    }
  }

  // ---- sound row (y 416..588)
  {
    constexpr float y = 416, h = 172;
    {  // oscillators
      const float x = 12, w = 420;
      b16::block(cv, x, y, w, h, colOsc, "OSCILLATORS");
      const float q = (w - 20.0f - 24.0f) / 4.0f;
      static const char* shapes[2] = {"Saw", "Pulse"};
      ImGui::PushID("a");
      duskx::segSwitchTone(a, t, cv, TwAShape, x + 10, y + 26, q, 24, shapes, 2, colOsc, 10.0f);
      ImGui::PopID();
      ImGui::PushID("b");
      duskx::segSwitchTone(a, t, cv, TwBShape, x + 18 + q, y + 26, q, 24, shapes, 2, colOsc, 10.0f);
      ImGui::PopID();
      duskx::toggleTone(a, t, cv, TwSync, x + 26 + 2 * q, y + 26, q, 24, "B sync", true, colOsc, 10.0f);
      duskx::toggleTone(a, t, cv, TwRing, x + 34 + 3 * q, y + 26, q, 24, "B ring", true, colOsc, 10.0f);
      // A and B cycles over one cycle of A.
      auto [w0, w1] = dusk::well(cv, x + 10, y + 58, w - 20, 44);
      {
        const bool pa = std::lround(pv(st, TwAShape)) == 1, pb = std::lround(pv(st, TwBShape)) == 1;
        const double da = std::clamp(0.5 * p01(st, TwAPw, 1), 0.02, 0.5), db = std::clamp(0.5 * p01(st, TwBPw, 1), 0.02, 0.5);
        const double ratio = std::pow(2.0, (static_cast<double>(static_cast<int>(pv(st, TwBPitch))) + pv(st, TwBDetune) / 100.0) / 12.0);
        const double bal = p01(st, TwBalance);
        // K-539: the waves under the A / B legend's line (their crests ran through its letters)
        const float legendB = w0.y + cv.d(3.0f) + cv.font(9.0f) + cv.d(2.0f), waveB = w1.y - cv.d(3.0f);
        const float padX = cv.d(8.0f), cy = (legendB + waveB) * 0.5f, amp = (waveB - legendB) * 0.5f;
        dusk::dashedLine(cv.dl, ImVec2(w0.x + padX, cy), ImVec2(w1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
        constexpr int N = 240;
        ImVec2 A[N + 1], B[N + 1];
        for (int i = 0; i <= N; ++i) {
          const double u = 2.0 * i / N;
          const float px = w0.x + padX + (w1.x - w0.x - 2 * padX) * static_cast<float>(i) / N;
          const double phB = bv(st, TwSync) ? (u - std::floor(u)) * ratio : u * ratio;
          A[i] = ImVec2(px, cy - static_cast<float>(oscAt(pa, da, u)) * amp);
          B[i] = ImVec2(px, cy - static_cast<float>(oscAt(pb, db, phB)) * amp);
        }
        dusk::glowPoly(cv.dl, B, N + 1, theme::withAlpha(colArp, static_cast<float>(0.35 + 0.65 * bal)), cv.d(1.3f), C.dark);
        dusk::glowPoly(cv.dl, A, N + 1, theme::withAlpha(colOsc, static_cast<float>(0.35 + 0.65 * (1.0 - bal))), cv.d(1.5f), C.dark);
        ImGui::PushFont(app().fontMono, cv.font(9.0f));
        const float lx = cv.p(x + 18, 0).x;
        const float nx = dusk::legendItem(cv, ImVec2(lx, cv.p(0, y + 61).y), colOsc, false, "A", C.textDim);
        dusk::legendItem(cv, ImVec2(nx, cv.p(0, y + 61).y), colArp, false, "B", C.textDim);
        ImGui::PopFont();
      }
      static const int ps[6] = {TwBalance, TwNoise, TwAPw, TwBPw, TwBPitch, TwBDetune};
      static const char* ls[6] = {"A / B", "Noise", "Width A", "Width B", "Pitch B", "Detune B"};
      knobRow(x, w, y + 110, ps, ls, 6, colOsc, rd);
    }
    {  // filter
      const float x = 440, w = 290;
      const int mode = std::clamp(static_cast<int>(std::lround(pv(st, TwFltMode))), 0, 2);
      b16::block(cv, x, y, w, h, colFlt, "FILTER", fmtHz(cutHz(p01(st, TwCutoff, 1))).c_str(), colFlt);
      static const char* modes[3] = {"Low pass", "Band pass", "High pass"};
      duskx::segSwitchTone(a, t, cv, TwFltMode, x + 10, y + 26, w - 20, 24, modes, 3, colFlt, 10.0f);
      auto [w0, w1] = dusk::well(cv, x + 10, y + 58, w - 20, 44);
      {
        const double fc = cutHz(p01(st, TwCutoff, 1)), reso = p01(st, TwReso);
        const float padX = cv.d(6.0f), top = w0.y + cv.d(4.0f), bot = w1.y - cv.d(4.0f);
        auto dbY = [&](double db) { return gl::clampSafe(top + static_cast<float>((12.0 - db) / 60.0) * (bot - top), top, bot); };
        for (double hz : {100.0, 1000.0, 10000.0}) {
          const float gx = w0.x + padX + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * (w1.x - w0.x - 2 * padX);
          dusk::dashedLine(cv.dl, ImVec2(gx, top), ImVec2(gx, bot), C.gridSub, cv.d(2.0f), cv.d(3.5f));
        }
        dusk::dashedLine(cv.dl, ImVec2(w0.x + padX, dbY(0)), ImVec2(w1.x - padX, dbY(0)), C.gridLine, cv.d(2.0f), cv.d(3.0f));
        constexpr int N = 120;
        ImVec2 pts[N + 1];
        for (int i = 0; i <= N; ++i) {
          const double u = static_cast<double>(i) / N, hz = 20.0 * std::pow(1000.0, u);
          pts[i] = ImVec2(w0.x + padX + static_cast<float>(u) * (w1.x - w0.x - 2 * padX),
                          dbY(20.0 * std::log10(std::max(1e-6, svfMag(mode, hz, fc, reso, sr)))));
        }
        dusk::fillUnder(cv.dl, pts, N + 1, bot, colFlt, 0.20f, 0.0f, top);
        dusk::glowPoly(cv.dl, pts, N + 1, colFlt, cv.d(1.6f), C.dark);
        dusk::graphDrag(a, t, "##fltgraph", w0, w1, TwCutoff, TwReso, "Filter: drag sideways for cutoff, up or down for resonance");
      }
      static const int ps[4] = {TwCutoff, TwReso, TwKeyTrk, TwVelTrk};
      static const char* ls[4] = {"Cutoff", "Resonance", "Key track", "Velocity"};
      knobRow(x, w, y + 110, ps, ls, 4, colFlt, rd);
    }
    {  // arpeggiator
      const float x = 738, w = 250;
      const int mode = std::clamp(static_cast<int>(std::lround(pv(st, TwArpMode))), 0, 4);
      const int range = std::clamp(static_cast<int>(std::lround(pv(st, TwArpRange))), 0, 3) + 1;
      b16::block(cv, x, y, w, h, colArp, "ARPEGGIATOR", mode == TaOff ? "off" : "on", mode == TaOff ? C.textDim : colArp);
      static const char* modes[5] = {"Off", "Up", "Down", "U+D", "Rnd"};
      duskx::segSwitchTone(a, t, cv, TwArpMode, x + 10, y + 26, w - 20, 24, modes, 5, colArp, 10.0f);
      static const char* ranges[4] = {"1 oct", "2 oct", "3 oct", "4 oct"};
      duskx::segSwitchTone(a, t, cv, TwArpRange, x + 10, y + 68, w - 20, 24, ranges, 4, colArp, 10.0f);
      // The order it plays a held C, E, G over the range (random: the notes it picks from).
      auto [w0, w1] = dusk::well(cv, x + 10, y + 108, w - 82, 54);
      {
        int seq[48];
        int n = 0;
        const int base[3] = {0, 4, 7};
        for (int o = 0; o < range && n < 24; ++o)
          for (int k = 0; k < 3; ++k) seq[n++] = base[k] + 12 * o;
        if (mode == TaDown) std::reverse(seq, seq + n);
        if (mode == TaUpDown)
          for (int i = n - 2; i > 0 && n < 47; --i) seq[n++] = seq[i];
        const int top = 12 * range;
        const float padX = cv.d(6.0f), y0 = w0.y + cv.d(6.0f), y1 = w1.y - cv.d(6.0f);
        const float stepW = (w1.x - w0.x - 2 * padX) / static_cast<float>(std::max(1, n));
        for (int i = 0; i < n; ++i) {
          const float px = w0.x + padX + stepW * static_cast<float>(i);
          const float py = y1 - (y1 - y0) * static_cast<float>(seq[i]) / static_cast<float>(top);
          const ImU32 c = mode == TaOff ? C.textFaint : mode == TaRandom ? theme::withAlpha(colArp, 0.45f) : colArp;
          cv.dl->AddRectFilled(ImVec2(px + cv.d(0.5f), py - cv.d(1.5f)), ImVec2(px + stepW - cv.d(0.5f), py + cv.d(1.5f)), c, cv.d(1.0f));
        }
      }
      duskx::knobCompact(a, t, cv, TwArpSync, x + w - 41, y + 108, kd, "Step", 60, colArp, false, mode == TaOff,
                         [&rd](double v) { return rd(TwArpSync, v); });
    }
  }

  // ---- effects row (y 596..716)
  {
    constexpr float y = 596, h = 120;
    {  // delay
      const float x = 12, w = 420;
      const bool on = bv(st, TwDlyOn);
      // (coordinator review: the section's switch is a compact pair at the right of its title row, no "on / off" caption)
      b16::block(cv, x, y, w, h, on ? colDly : 0, "DELAY");
      duskx::sectionPower(a, t, cv, TwDlyOn, x + w - 10 - 20, y + 5, 20, "Delay", colDly);  // K-542: the section's power switch
      static const int ps[7] = {TwDlyL, TwDlyR, TwDlyFb, TwDlyDepth, TwDlyLoCut, TwDlyHiCut, TwDlyWet};
      static const char* ls[7] = {"Left", "Right", "Feedback", "Depth", "Low cut", "High cut", "Wet"};
      const float cell = (w - 20.0f) / 7.0f;
      for (int i = 0; i < 7; ++i) {
        const int p = ps[i];
        duskx::knobCompact(a, t, cv, p, x + 10.0f + cell * (static_cast<float>(i) + 0.5f), y + 40, kd, ls[i], cell - 4.0f, colDly, false, !on,
                           [&rd, p](double v) { return rd(p, v); });
      }
    }
    {  // chorus
      const float x = 440, w = 220;
      const bool on = bv(st, TwChoOn);
      b16::block(cv, x, y, w, h, on ? colCho : 0, "CHORUS");
      duskx::sectionPower(a, t, cv, TwChoOn, x + w - 10 - 20, y + 5, 20, "Chorus", colCho);  // K-542: the section's power switch
      static const int ps[3] = {TwChoRate, TwChoDepth, TwChoWet};
      static const char* ls[3] = {"Rate", "Depth", "Wet"};
      const float cell = (w - 20.0f) / 3.0f;
      for (int i = 0; i < 3; ++i) {
        const int p = ps[i];
        duskx::knobCompact(a, t, cv, p, x + 10.0f + cell * (static_cast<float>(i) + 0.5f), y + 40, kd, ls[i], cell - 4.0f, colCho, false, !on,
                           [&rd, p](double v) { return rd(p, v); });
      }
    }
    {  // trance gate
      const float x = 668, w = 320;
      b16::block(cv, x, y, w, h, colGate, "GATE", "16 steps");
      const float sw = (w - 20.0f) / 16.0f;
      for (int s = 0; s < kTwGateSteps; ++s) {
        ImGui::PushID(s);
        const bool on = bv(st, TwGate1 + s);
        const ParamId pid = t.pid(TwGate1 + s);
        const ImVec2 p0 = cv.p(x + 10 + sw * static_cast<float>(s) + 1.0f, y + 26), p1 = cv.p(x + 10 + sw * static_cast<float>(s + 1) - 1.0f, y + 50);
        ImGui::SetCursorScreenPos(p0);
        audit::nextGridCell();  // K-544: the gate steps are a cell grid, not a button row
        const bool clicked = ImGui::InvisibleButton("##gs", ImVec2(p1.x - p0.x, p1.y - p0.y));
        const bool hov = ImGui::IsItemHovered();
        audit::bindControl(pid);
        pui::devItemHere(pid);
        if (clicked) a.doc.setParam(pid, on ? 0.0 : 1.0, false);
        if (auto desc = describeParam(a.doc.song(), pid)) pui::paramMenuItem(a, pid, *desc);
        if (on) b16::faceOn(cv, p0, p1, colGate);
        else b16::faceOff(cv, p0, p1, hov);
        if (hov) a.setHint(keycaps::fill(on ? i18n::N_("Gate step %s: open   (click to switch)") : i18n::N_("Gate step %s: closed   (click to switch)"), {std::to_string(s + 1)}));
        ImGui::PopID();
      }
      static const int ps[3] = {TwGateSmooth, TwGateMix, TwGateSync};
      static const char* ls[3] = {"Smooth", "Mix", "Step"};
      knobRow(x, w, y + 58, ps, ls, 3, colGate, rd);
    }
  }

  // ---- audition keyboard (y 724..796)
  dusk::card(cv, 12, 724, kW - 24, 72);
  duskx::auditionKeys(a, t, cv, 20, 730, kW - 40, 60, 36, 43);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths

namespace gl::packs::synths::va {
void drawTwinVaEditor(App& a, const PluginTarget& t, float width) { gl::packs::synths::drawTwinVaEditorB16(a, t, width); }
}  // namespace gl::packs::synths::va
