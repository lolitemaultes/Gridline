// Gridline — "synths" pack: Analog Synth (gl.analog) — K-401 Batch 2 Option A
// ("Dusk Grid Modular Synthesizer Stage"), preserving all 107 real parameters:
//   - Top master & velocity bar + live 3-Osc + Sub composite output waveform scope
//   - Row 1: 3 colour-coded Oscillator cards (Amber/Sky/Lime) with live Sync/PW
//     cycle scopes, cross-mod selectors, and 5-channel Source Mixer & Sub
//   - Row 2: Interactive 8-mode Filter Bode (with envelope target shadow),
//     triple visual ADSR envelopes (Amp / Filter / Mod), and dual syncable LFOs
//   - Row 3: Voice / Glide / Unison fan, Arp sparkline, 4-slot Mod Matrix,
//     and 4-stage visual FX Rack (Drive saturation, Chorus, Delay, Reverb).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "analog_laws.h"
#include "synths_dusk_ui.h"
#include "synths_widgets.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths {

namespace {

constexpr float kAnalogW = 1080.0f;
constexpr float kAnalogH = 696.0f;

float aval(const PluginState& st, int k, float def = 0.0f) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int aival(const PluginState& st, int k, int def = 0) { return static_cast<int>(std::lround(aval(st, k, static_cast<float>(def)))); }
bool abval(const PluginState& st, int k) { return aval(st, k) >= 0.5f; }

double evalAnalogOsc(int wave, double ph, double pw, int mod, double modAmt, double syncRatio) {
  double q = ph - std::floor(ph);
  if (mod == ModSync) {
    const double mult = analog::syncPreviewRatio(syncRatio, modAmt);
    q = std::fmod(q * mult, 1.0);
  }
  double v = 0.0;
  switch (wave) {
    case WaveSine: v = std::sin(dsp::kTwoPi * q); break;
    case WaveTriangle: v = 1.0 - 4.0 * std::fabs(q - 0.5); break;
    case WaveSaw: v = 2.0 * q - 1.0; break;
    case WavePulse: v = q < pw ? 0.88 : -0.88; break;
    default: v = hashUnit(static_cast<uint32_t>(q * 313.0) + 17u) * 0.85; break;
  }
  if (mod == ModRing) v *= (1.0 - modAmt) + modAmt * std::sin(dsp::kTwoPi * ph * 3.0);
  if (mod == ModFm) v = std::sin(dsp::kTwoPi * q + modAmt * 2.4 * std::sin(dsp::kTwoPi * ph * 2.0));
  return std::clamp(v, -1.2, 1.2);
}

float logTimeNorm(double sec, double mn, double mx) {
  const double s = gl::clampSafe(sec, mn, mx);
  return static_cast<float>(std::log(s / mn) / std::log(mx / mn));
}

void drawRightArrow(ImDrawList* dl, ImVec2 c, float halfLen, ImU32 col) {
  dl->AddLine(ImVec2(c.x - halfLen, c.y), ImVec2(c.x + halfLen, c.y), col, 1.2f);
  dl->AddLine(ImVec2(c.x + halfLen - halfLen * 0.55f, c.y - halfLen * 0.55f), ImVec2(c.x + halfLen, c.y), col, 1.2f);
  dl->AddLine(ImVec2(c.x + halfLen - halfLen * 0.55f, c.y + halfLen * 0.55f), ImVec2(c.x + halfLen, c.y), col, 1.2f);
}

void drawCompositeScope(App& a, const PluginTarget& t, const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(5.0f), padT = cv.d(14.5f);
  const float cy = p0.y + padT + (h - padT - cv.d(3.0f)) * 0.5f;
  const float amp = std::max(4.0f, (h - padT - cv.d(3.0f)) * 0.41f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  for (float u : {0.25f, 0.50f, 0.75f}) {
    const float gx = p0.x + w * u;
    cv.dl->AddLine(ImVec2(gx, p0.y + padT), ImVec2(gx, p1.y - cv.d(3.0f)), C.gridSub, 1.0f);
  }

  const bool on[3] = {abval(st, anOsc(0, OscOn)), abval(st, anOsc(1, OscOn)), abval(st, anOsc(2, OscOn))};
  const int wave[3] = {aival(st, anOsc(0, OscWave)), aival(st, anOsc(1, OscWave)), aival(st, anOsc(2, OscWave))};
  const float coarse[3] = {aval(st, anOsc(0, OscCoarse)), aval(st, anOsc(1, OscCoarse)), aval(st, anOsc(2, OscCoarse))};
  const float lvl[3] = {aval(st, anOsc(0, OscLevel)), aval(st, anOsc(1, OscLevel)), aval(st, anOsc(2, OscLevel))};
  const float pw[3] = {aval(st, anOsc(0, OscPw), 0.5f), aval(st, anOsc(1, OscPw), 0.5f), aval(st, anOsc(2, OscPw), 0.5f)};
  const int mod[3] = {aival(st, anOsc(0, OscMod)), aival(st, anOsc(1, OscMod)), aival(st, anOsc(2, OscMod))};
  const float mamt[3] = {aval(st, anOsc(0, OscModAmt)), aval(st, anOsc(1, OscModAmt)), aval(st, anOsc(2, OscModAmt))};
  const float subLvl = aval(st, AnSubLevel);
  const int subOct = aival(st, AnSubOct);
  const int subWave = aival(st, AnSubWave);
  const float noiseLvl = aval(st, AnNoise);
  const float drive = aval(st, AnFxDrive);

  constexpr int N = 120;
  ImVec2 pts[N + 1];
  const double driveGain = 0.72 + drive * 2.2;
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    double sum = 0.0;
    for (int k = 0; k < 3; ++k) {
      if (!on[k] || lvl[k] <= 0.001f) continue;
      const int src = (k + 2) % 3;
      const double mul = std::clamp(std::pow(2.0, coarse[k] / 12.0), 0.5, 4.0) * 2.0;
      const double srat = std::pow(2.0, (coarse[k] - coarse[src]) / 12.0);
      sum += evalAnalogOsc(wave[k], u * mul + k * 0.07, pw[k], mod[k], mamt[k], srat) * lvl[k];
    }
    if (subLvl > 0.001f) {
      const double sph = u * (subOct == 1 ? 1.0 : 2.0);
      const double sv = subWave == 0 ? std::sin(dsp::kTwoPi * sph) : (std::sin(dsp::kTwoPi * sph) >= 0.0 ? 1.0 : -1.0);
      sum += sv * subLvl * 0.55;
    }
    if (noiseLvl > 0.001f) sum += hashUnit(static_cast<uint32_t>(i * 977 + 53)) * noiseLvl * 0.35;
    const double y = std::tanh(sum * driveGain);
    pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * (w - padX * 2.0f), cy - static_cast<float>(y) * amp);
  }
  dusk::fillUnder(cv.dl, pts, N + 1, cy, C.hot, 0.24f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, pts, N + 1, C.hot, cv.d(1.55f), C.dark);

  if (const ScopeTap* tap = t.tap(a)) {
    static float tapBuf[1024];
    if (tap->read(tapBuf, 1024)) {
      float pk = 0.0f;
      for (float v : tapBuf) pk = std::max(pk, std::fabs(v));
      if (pk > 0.005f) {
        int start = 0;
        for (int i = 511; i > 1; --i)
          if (tapBuf[i - 1] <= 0.0f && tapBuf[i] > 0.0f) {
            start = i;
            break;
          }
        ImVec2 lpts[96];
        const float sc = amp / std::max(pk, 0.35f);
        for (int i = 0; i < 96; ++i) {
          const float u = static_cast<float>(i) / 95.0f;
          lpts[i] = ImVec2(p0.x + padX + u * (w - padX * 2.0f), cy - tapBuf[std::min(1023, start + i * 4)] * sc);
        }
        cv.dl->AddPolyline(lpts, 96, theme::withAlpha(C.mod, 0.55f), 0, cv.d(1.1f));
      }
    }
  }

  const float fsz = cv.font(9.0f);
  ImGui::PushFont(a.fontMonoBold, fsz);
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(2.0f)), C.textDim, "COMPOSITE 3-OSC + SUB OUTPUT");
  static const char* kFltShort[8] = {"LP12", "LP24", "BP12", "BP24", "HP12", "HP24", "NOTCH", "PEAK"};
  char badgeBuf[48];
  const int uniV = std::clamp(aival(st, AnUniVoices, 1), 1, 8);
  const int fm = std::clamp(aival(st, AnFltMode, FltLp24), 0, 7);
  std::snprintf(badgeBuf, sizeof badgeBuf, "%dx UNISON · %s", uniV, kFltShort[fm]);
  const ImVec2 bsz = ui::TextSizeExact(badgeBuf);
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - bsz.x, p0.y + cv.d(2.0f)), C.mod, badgeBuf);
  ImGui::PopFont();
}

void drawOscPreview(const dusk::Canvas& cv, const PluginState& st, int k, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const bool on = abval(st, anOsc(k, OscOn));
  const int wave = std::clamp(aival(st, anOsc(k, OscWave)), 0, WaveCount - 1);
  const double pw = aval(st, anOsc(k, OscPw), 0.5f);
  const int mod = std::clamp(aival(st, anOsc(k, OscMod)), 0, ModKindCount - 1);
  const double modAmt = aval(st, anOsc(k, OscModAmt));
  const int src = (k + 2) % 3;
  const double srat = std::pow(2.0, (aval(st, anOsc(k, OscCoarse)) - aval(st, anOsc(src, OscCoarse))) / 12.0);
  const bool hasTopText = mod > 0 || wave == WavePulse;
  const float padX = cv.d(4.0f), padT = cv.d(hasTopText ? 14.5f : 4.0f);
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float cy = p0.y + padT + (h - padT - cv.d(3.0f)) * 0.5f;
  const float amp = std::max(3.0f, (h - padT - cv.d(3.0f)) * 0.40f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  constexpr int N = 76;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double v = evalAnalogOsc(wave, u * 2.0, pw, mod, modAmt, srat);
    pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * (w - padX * 2.0f), cy - static_cast<float>(v) * amp);
  }
  const ImU32 drawCol = duskx::dimmedCol(cv, col, !on);
  dusk::fillUnder(cv.dl, pts, N + 1, cy, drawCol, on ? 0.22f : 0.08f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, pts, N + 1, drawCol, cv.d(1.5f), C.dark && on);

  const float fsz = cv.font(9.0f);
  if (wave == WavePulse) {
    char b[20];
    std::snprintf(b, sizeof b, "PW %d%%", static_cast<int>(std::lround(pw * 100.0)));
    ImGui::PushFont(app().fontMono, fsz);
    cv.dl->AddText(ImVec2(p0.x + cv.d(5.0f), p0.y + cv.d(2.0f)), C.textDim, b);
    ImGui::PopFont();
  }
  if (mod > 0) {
    static const char* kModLbl[4] = {"", "SYNC", "RING", "FM"};
    static const char* kSrcLbl[3] = {"OSC 3", "OSC 1", "OSC 2"};
    char b[28];
    std::snprintf(b, sizeof b, "%s <- %s", kModLbl[mod], kSrcLbl[k]);
    ImGui::PushFont(app().fontMonoBold, fsz);
    const ImVec2 ts = ui::TextSizeExact(b);
    cv.dl->AddText(ImVec2(p1.x - cv.d(5.0f) - ts.x, p0.y + cv.d(2.0f)), C.hot, b);
    ImGui::PopFont();
  }
}

void drawLfoScope(const dusk::Canvas& cv, const PluginState& st, int l, ImVec2 p0, ImVec2 p1, ImU32 col) {
  const auto& C = cv.c;
  const int shape = std::clamp(aival(st, anLfo(l, LfoShapeP)), 0, LfoShapeCount - 1);
  const bool sync = abval(st, anLfo(l, LfoSync));
  const double rate = aval(st, anLfo(l, LfoRate), 2.0f);
  const int div = std::clamp(aival(st, anLfo(l, LfoDiv), Div1_4), 0, DivCount - 1);
  const float fadeN = logTimeNorm(aval(st, anLfo(l, LfoDelay), 0.001f), 0.001, 5.0);
  const bool active = aival(st, anLfo(l, LfoDest)) != AdNone;
  const float padX = cv.d(4.0f), padT = cv.d(13.5f);
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float cy = p0.y + padT + (h - padT - cv.d(3.0f)) * 0.5f;
  const float amp = std::max(3.0f, (h - padT - cv.d(3.0f)) * 0.41f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));

  constexpr int N = 64;
  ImVec2 pts[N + 1], envPts[N + 1];
  const float fadeSpan = std::max(0.05f, fadeN * 0.72f);
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double fadeEnv = fadeN < 0.02f ? 1.0 : std::min(1.0, u / fadeSpan);
    const double ph = std::fmod(u * 2.0, 1.0);
    const uint64_t cyc = static_cast<uint64_t>(u * 4.0);
    const double raw = lfoValue(shape, ph, cyc, static_cast<uint32_t>(l * 91 + 7));
    const float px = p0.x + padX + static_cast<float>(u) * (w - padX * 2.0f);
    pts[i] = ImVec2(px, cy - static_cast<float>(raw * fadeEnv) * amp);
    envPts[i] = ImVec2(px, cy - static_cast<float>(fadeEnv) * amp);
  }
  for (int i = 0; i < N; i += 2)
    cv.dl->AddLine(envPts[i], envPts[i + 1], theme::withAlpha(C.textDim, 0.42f), 1.0f);
  const ImU32 lcol = duskx::dimmedCol(cv, col, !active);
  dusk::glowPoly(cv.dl, pts, N + 1, lcol, cv.d(1.45f), C.dark && active);


  static const char* kDivTxt[DivCount] = {"1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T",
                                          "1/8D", "1/4",   "1/4D", "1/2",  "1 bar", "2 bars", "4 bars"};
  const std::string tag = sync ? std::string(kDivTxt[div]) : duskx::fmtRateHz(rate);
  const float fsz = cv.font(9.0f);
  ImGui::PushFont(app().fontMonoBold, fsz);
  const ImVec2 ts = ui::TextSizeExact(tag.c_str());
  cv.dl->AddText(ImVec2(p1.x - cv.d(4.0f) - ts.x, p0.y + cv.d(2.0f)), col, tag.c_str());
  ImGui::PopFont();
}

void drawUnisonFan(const dusk::Canvas& cv, int voices, float detune, float spread, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padT = cv.d(14.5f), baseY = p1.y - cv.d(5.0f), cx = (p0.x + p1.x) * 0.5f;
  dusk::dashedLine(cv.dl, ImVec2(cx, p0.y + padT), ImVec2(cx, baseY), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(5.0f), baseY), ImVec2(p1.x - cv.d(5.0f), baseY), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  const float effSpread = std::max(0.18f, spread);
  for (int i = 0; i < voices; ++i) {
    const float t = voices == 1 ? 0.0f : (static_cast<float>(i) / static_cast<float>(voices - 1)) * 2.0f - 1.0f;
    const float sx = cx + t * effSpread * (w * 0.42f);
    const float barH = std::max(cv.d(5.0f), (baseY - (p0.y + padT) - cv.d(2.0f)) * (1.0f - std::fabs(t) * 0.25f));
    const ImU32 sc = std::fabs(t) < 0.35f ? C.hot : C.mod;
    cv.dl->AddLine(ImVec2(sx, baseY), ImVec2(sx, baseY - barH), sc, cv.d(2.2f));
    dusk::glowDot(cv.dl, ImVec2(sx, baseY - barH), cv.d(2.0f), sc, C.dark);
  }
  const float fsz = cv.font(9.0f);
  char lbuf[20], rbuf[20];
  std::snprintf(lbuf, sizeof lbuf, "%dV UNISON", voices);
  std::snprintf(rbuf, sizeof rbuf, "+/-%d ct", static_cast<int>(std::lround(analog::unisonSpreadCents(detune))));
  ImGui::PushFont(app().fontMonoBold, fsz);
  cv.dl->AddText(ImVec2(p0.x + cv.d(5.0f), p0.y + cv.d(2.0f)), C.textDim, lbuf);
  const ImVec2 rsz = ui::TextSizeExact(rbuf);
  cv.dl->AddText(ImVec2(p1.x - cv.d(5.0f) - rsz.x, p0.y + cv.d(2.0f)), C.hot, rbuf);
  ImGui::PopFont();
  (void)h;
}

void drawArpSpark(const dusk::Canvas& cv, bool on, int mode, int oct, float gate, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, padL = cv.d(6.0f), padT = cv.d(14.5f), baseY = p1.y - cv.d(5.0f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + cv.d(4.0f), baseY), ImVec2(p1.x - cv.d(4.0f), baseY), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  static const float kPat[5][8] = {
      {0.18f, 0.36f, 0.54f, 0.72f, 0.90f, 0.40f, 0.65f, 0.95f},  // Up
      {0.95f, 0.78f, 0.60f, 0.42f, 0.24f, 0.72f, 0.48f, 0.20f},  // Down
      {0.20f, 0.45f, 0.72f, 0.95f, 0.72f, 0.45f, 0.20f, 0.58f},  // Up-down
      {0.62f, 0.22f, 0.90f, 0.40f, 0.78f, 0.30f, 0.85f, 0.52f},  // Random
      {0.35f, 0.75f, 0.25f, 0.88f, 0.50f, 0.68f, 0.32f, 0.82f},  // As played
  };
  const int mi = std::clamp(mode, 0, 4);
  const float sw = (w - padL * 2.0f) / 8.0f;
  const float spanH = std::max(4.0f, baseY - (p0.y + padT) - cv.d(4.0f));
  for (int i = 0; i < 8; ++i) {
    const float sx = p0.x + padL + static_cast<float>(i) * sw;
    const float sy = baseY - cv.d(4.0f) - kPat[mi][i] * spanH;
    const float bw = std::max(cv.d(3.0f), sw * std::clamp(gate, 0.12f, 0.95f) - cv.d(1.2f));
    const ImU32 bc = duskx::dimmedCol(cv, C.mod, !on);
    cv.dl->AddRectFilled(ImVec2(sx + cv.d(0.5f), sy), ImVec2(sx + cv.d(0.5f) + bw, sy + cv.d(3.6f)), theme::withAlpha(bc, 0.88f), cv.d(1.2f));
  }
  static const char* kModeCap[5] = {"UP", "DOWN", "UP-DOWN", "RAND", "PLAYED"};
  char cap[32];
  std::snprintf(cap, sizeof cap, "%s · %d OCT", kModeCap[mi], std::clamp(oct, 1, 4));
  const float fsz = cv.font(9.0f);
  ImGui::PushFont(app().fontMonoBold, fsz);
  cv.dl->AddText(ImVec2(p0.x + cv.d(5.0f), p0.y + cv.d(2.0f)), C.textDim, cap);
  ImGui::PopFont();
}

}  // namespace

void drawAnalogEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID("gl.analog");
  const dusk::Canvas cv = dusk::begin(width, kAnalogW, kAnalogH);
  const auto& C = cv.c;
  const duskx::ExtColors E = duskx::extColors(cv);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;

  // =========================================================================
  // TOP MASTER & COMPOSITE BAR (y=8..66, h=58)
  // =========================================================================
  dusk::card(cv, 12, 8, 1056, 58);
  duskx::valueBarCompact(a, t, cv, AnTranspose, 22, 13, 130, 22, "Transpose", C.hot, 9.8f, duskx::fmtSt);
  duskx::valueBarCompact(a, t, cv, AnFine, 158, 13, 130, 22, "Fine Tune", C.hot, 9.8f, duskx::fmtCt);
  duskx::valueBarCompact(a, t, cv, AnPan, 294, 13, 130, 22, "Pan", C.mod, 9.8f, duskx::fmtPan);
  duskx::valueBarCompact(a, t, cv, AnVolume, 430, 13, 136, 22, "Volume", C.hot, 9.8f, duskx::fmtPct01);

  duskx::valueBarCompact(a, t, cv, AnVelAmp, 22, 39, 174, 22, "Velocity \xE2\x86\x92 Volume", C.led, 9.8f, duskx::fmtPct01);
  duskx::valueBarCompact(a, t, cv, AnVelFilter, 204, 39, 174, 22, "Velocity \xE2\x86\x92 Cutoff", C.mod, 9.8f, duskx::fmtPct01);
  {
    int activeOscs = 0;
    for (int k = 0; k < 3; ++k)
      if (abval(st, anOsc(k, OscOn))) ++activeOscs;
    static const char* kFltShort[8] = {"LP12", "LP24", "BP12", "BP24", "HP12", "HP24", "NTC", "PEAK"};
    const int fm = std::clamp(aival(st, AnFltMode, FltLp24), 0, 7);
    const bool anyFx = aval(st, AnFxDrive) > 0.01f || abval(st, AnChoOn) || abval(st, AnDlyOn) || abval(st, AnRevOn);
    char chainBuf[48];
    std::snprintf(chainBuf, sizeof chainBuf, anyFx ? "%d OSC \xE2\x86\x92 %s \xE2\x86\x92 FX" : "%d OSC \xE2\x86\x92 %s", activeOscs, kFltShort[fm]);
    dusk::readout(cv, 386, 39, 180, 22, "Chain", chainBuf, 0.0f, 0, false, C.textDim);
  }
  {
    auto [cp0, cp1] = dusk::well(cv, 576, 13, 482, 48);
    drawCompositeScope(a, t, cv, st, cp0, cp1);
  }

  // =========================================================================
  // ROW 1: 3 OSCILLATOR CARDS + 5-CHANNEL SOURCE MIXER & SUB (y=74..270, h=196)
  // =========================================================================
  static const char* kOscTitles[3] = {"OSC 1", "OSC 2", "OSC 3"};
  static const char* kWavePills[5] = {"Sin", "Tri", "Saw", "Pls", "Nse"};
  static const char* kModPills[4] = {"Off", "Sync", "Ring", "FM"};
  static const char* kModBy[3] = {"MOD BY OSC 3", "MOD BY OSC 1", "MOD BY OSC 2"};
  const ImU32 oscCol[3] = {C.hot, C.mod, C.led};

  for (int k = 0; k < 3; ++k) {
    ImGui::PushID(k + 200);
    const float x = 12.0f + static_cast<float>(k) * 290.0f;
    const bool on = abval(st, anOsc(k, OscOn));
    dusk::card(cv, x, 74, 282, 196, k == 0 && on);
    dusk::cardStripe(cv, x, 74, 282, oscCol[k]);
    duskx::powerTitleToggle(a, t, cv, anOsc(k, OscOn), x + 10, 81, 68, 19, kOscTitles[k], oscCol[k]);
    duskx::segSwitchTone(a, t, cv, anOsc(k, OscWave), x + 86, 81, 186, 19, kWavePills, 5, oscCol[k], 9.4f);  // K-544: 8 px from the power title
    {
      auto [op0, op1] = dusk::well(cv, x + 10, 106, 262, 44);
      drawOscPreview(cv, st, k, op0, op1, oscCol[k]);
    }
    duskx::knobCompact(a, t, cv, anOsc(k, OscCoarse), x + 43, 155, 24, "Coarse", 62, oscCol[k], false, !on, duskx::fmtSt);
    duskx::knobCompact(a, t, cv, anOsc(k, OscFine), x + 108, 155, 24, "Fine", 62, 0, false, !on, duskx::fmtCt);
    duskx::knobCompact(a, t, cv, anOsc(k, OscPw), x + 173, 155, 24, "Pulse W", 62, oscCol[k], false, !on, duskx::fmtPct01);
    duskx::knobCompact(a, t, cv, anOsc(k, OscModAmt), x + 238, 155, 24, "Mod Amt", 62, E.purple, false, !on, duskx::fmtPct01);

    {
      const float mfs = cv.font(9.2f);
      ImGui::PushFont(a.fontMonoBold, mfs);
      const ImVec2 mp0 = cv.p(x + 10, 217), mp1 = cv.p(x + 88, 237);
      const float mty = theme::textTop(ImGui::GetFont(), mfs, mp0.y, mp1.y - mp0.y);
      cv.dl->AddText(ImVec2(mp0.x, mty), C.textDim, kModBy[k]);
      ImGui::PopFont();
    }
    duskx::segSwitchTone(a, t, cv, anOsc(k, OscMod), x + 94, 217, 178, 20, kModPills, 4, E.purple, 9.4f);

    char foot[48];
    const int lvlPct = static_cast<int>(std::lround(aval(st, anOsc(k, OscLevel)) * 100.0f));
    if (on) std::snprintf(foot, sizeof foot, "Level routed via Mixer (%d%%)", lvlPct);
    else std::snprintf(foot, sizeof foot, "Bypassed - click %s power to enable", kOscTitles[k]);
    ImGui::PushFont(nullptr, cv.font(9.8f));
    cv.dl->AddText(cv.p(x + 10, 245), C.textDim, foot);
    ImGui::PopFont();
    ImGui::PopID();
  }

  // Source Mixer & Sub Card (x=882, y=74, w=186, h=196)
  dusk::card(cv, 882, 74, 186, 196);
  dusk::caption(cv, 892, 82, 166, "SOURCE MIXER & SUB");
  static const char* kSubOcts[2] = {"-1 oct", "-2 oct"};
  static const char* kSubWaves[2] = {"Sub Sin", "Sub Sqr"};
  duskx::segSwitchTone(a, t, cv, AnSubOct, 892, 98, 79, 19, kSubOcts, 2, C.hot, 8.8f);  // K-544: two choices, a group gap apart
  duskx::segSwitchTone(a, t, cv, AnSubWave, 979, 98, 79, 19, kSubWaves, 2, C.mod, 8.8f);
  const int mixParams[5] = {anOsc(0, OscLevel), anOsc(1, OscLevel), anOsc(2, OscLevel), AnSubLevel, AnNoise};
  static const char* kMixLbls[5] = {"O1", "O2", "O3", "SUB", "NSE"};
  const ImU32 mixCols[5] = {C.hot, C.mod, C.led, E.purple, C.textDim};
  for (int i = 0; i < 5; ++i) {
    duskx::vFader(a, t, cv, mixParams[i], 907.0f + static_cast<float>(i) * 34.0f, 128.0f, 100.0f, kMixLbls[i], 33.0f, mixCols[i], true,
                  duskx::fmtPct01, 9.2f, 8.8f);
  }

  // =========================================================================
  // ROW 2: FILTER (280) | 3 ENVELOPES (3x140) | DUAL LFOs (2x163) (y=278..482, h=204)
  // =========================================================================
  // Filter Card (x=12, w=280)
  dusk::card(cv, 12, 278, 280, 204);
  dusk::cardTitle(cv, 22, 285, "Filter", true, true, C.led);
  const int fltMode = std::clamp(aival(st, AnFltMode, FltLp24), 0, 7);
  {
    auto [fp0, fp1] = dusk::well(cv, 22, 305, 260, 62);
    const double cutoff = std::clamp(static_cast<double>(aval(st, AnCutoff, 4000.0f)), 20.0, 20000.0);
    const double reso = std::clamp(static_cast<double>(aval(st, AnReso, 0.15f)), 0.0, 1.0);
    const double fenv = aval(st, AnFltEnv, 0.3f);
    const double envCut = analog::envPeakCutoffHz(cutoff, fenv);
    auto magFn = [&](double hz) { return dsp::gainToDb(MultiFilter::magnitude(fltMode, hz, cutoff, reso, sr)); };
    auto envFn = [&](double hz) { return dsp::gainToDb(MultiFilter::magnitude(fltMode, hz, envCut, reso, sr)); };
    duskx::drawFilterBodeCurve(cv, fp0, fp1, magFn, envFn, std::fabs(fenv) > 0.02, cutoff, C.hot, C.mod, true);

    dusk::graphDrag(a, t, "##an_flt_bode", fp0, fp1, AnCutoff, AnReso, "Filter response: drag sideways for cutoff, up or down for resonance");
  }
  static const char* kFltPills[8] = {"LP12", "LP24", "BP12", "BP24", "HP12", "HP24", "Ntc", "Peak"};
  duskx::segSwitchTone(a, t, cv, AnFltMode, 22, 372, 260, 20, kFltPills, 8, C.hot, 8.8f);
  duskx::knobCompact(a, t, cv, AnCutoff, 48, 399, 24, "Cutoff", 50, C.hot, true, false, duskx::fmtHzCompact, 9.5f, 9.0f);
  duskx::knobCompact(a, t, cv, AnReso, 100, 399, 24, "Reso", 50, C.hot, false, false, duskx::fmtPct01, 9.5f, 9.0f);
  duskx::knobCompact(a, t, cv, AnDrive, 152, 399, 24, "Drive", 50, C.danger, false, false, duskx::fmtPct01, 9.5f, 9.0f);
  duskx::knobCompact(a, t, cv, AnFltEnv, 204, 399, 24, "Env Amt", 50, C.mod, false, false, duskx::fmtBipPct, 9.5f, 9.0f);
  duskx::knobCompact(a, t, cv, AnKeyTrack, 256, 399, 24, "Key Trk", 50, C.led, false, false, duskx::fmtPct01, 9.5f, 9.0f);

  // Triple Visual ADSR Envelopes (x=298, 444, 590; w=140, h=204; 33px per fader column!)
  struct EnvDef {
    const char* name;
    int pA, pD, pS, pR;
    ImU32 col;
  };
  const EnvDef envs[3] = {
      {"AMP ENV", AnAmpA, AnAmpD, AnAmpS, AnAmpR, C.hot},
      {"FILTER ENV", AnFenA, AnFenD, AnFenS, AnFenR, C.mod},
      {"MOD ENV", AnModA, AnModD, AnModS, AnModR, C.led},
  };
  static const char* kAdsrLbls[4] = {"A", "D", "S", "R"};
  for (int i = 0; i < 3; ++i) {
    ImGui::PushID(i + 300);
    const float x = 298.0f + static_cast<float>(i) * 146.0f;
    dusk::card(cv, x, 278, 140, 204);
    dusk::caption(cv, x + 8, 286, 124, envs[i].name);
    {
      auto [ep0, ep1] = dusk::well(cv, x + 8, 302, 124, 44);
      const float aN = logTimeNorm(aval(st, envs[i].pA, 0.003f), 0.001, 10.0);
      const float dN = logTimeNorm(aval(st, envs[i].pD, 0.3f), 0.005, 10.0);
      const float sN = std::clamp(aval(st, envs[i].pS, 0.5f), 0.0f, 1.0f);
      const float rN = logTimeNorm(aval(st, envs[i].pR, 0.25f), 0.005, 15.0);
      duskx::drawAdsrCurve(cv, ep0, ep1, aN, dN, sN, rN, envs[i].col);
    }
    const int ep[4] = {envs[i].pA, envs[i].pD, envs[i].pS, envs[i].pR};
    for (int j = 0; j < 4; ++j) {
      auto fmt = j == 2 ? std::function<std::string(double)>(duskx::fmtPct01)
                        : std::function<std::string(double)>(duskx::fmtCompactSec);
      duskx::vFader(a, t, cv, ep[j], x + 20.5f + static_cast<float>(j) * 33.0f, 353.0f, 47.0f, kAdsrLbls[j], 32.0f, envs[i].col, true,
                    fmt, 9.4f, 8.8f);
    }
    if (i == 0) {
      dusk::readout(cv, x + 8, 449, 124, 23, "Curve", analog::kAmpCurve, aval(st, AnVolume, 0.7f), C.hot, false, C.hot);
    } else if (i == 1) {
      const float fe = aval(st, AnFltEnv, 0.3f);
      char dbuf[24];
      std::snprintf(dbuf, sizeof dbuf, "%+d%% Cut", static_cast<int>(std::lround(fe * 100.0f)));
      dusk::readout(cv, x + 8, 449, 124, 23, "Depth", dbuf, (fe + 1.0f) * 0.5f, C.mod, true, C.mod);
    } else {
      duskx::comboFieldCompact(a, t, cv, AnModDest, x + 8, 433, 124, 20, "To", C.led, 9.2f);
      duskx::valueBarCompact(a, t, cv, AnModAmt, x + 8, 456, 124, 20, "Amt", C.led, 9.2f, duskx::fmtBipPct, E.purple);
    }
    ImGui::PopID();
  }

  // Dual LFO Cards (x=736, 905; w=163, h=204)
  for (int l = 0; l < 2; ++l) {
    ImGui::PushID(l + 400);
    const float x = 736.0f + static_cast<float>(l) * 169.0f;
    const ImU32 lCol = l == 0 ? C.mod : E.purple;
    const bool sync = abval(st, anLfo(l, LfoSync));
    const bool active = aival(st, anLfo(l, LfoDest)) != AdNone;
    dusk::card(cv, x, 278, 163, 204);
    dusk::cardTitle(cv, x + 8, 285, l == 0 ? "LFO 1" : "LFO 2", active, true, lCol);
    duskx::toggleTone(a, t, cv, anLfo(l, LfoSync), x + 66, 284, 40, 18, "Sync", false, lCol, 8.8f);  // K-544: a group gap apart
    duskx::toggleTone(a, t, cv, anLfo(l, LfoRetrig), x + 114, 284, 41, 18, "Retrig", false, lCol, 8.8f);
    {
      auto [lp0, lp1] = dusk::well(cv, x + 8, 306, 147, 38);
      drawLfoScope(cv, st, l, lp0, lp1, lCol);
    }
    duskx::comboFieldCompact(a, t, cv, anLfo(l, LfoShapeP), x + 8, 350, 92, 20, nullptr, lCol, 9.4f);
    duskx::comboFieldCompact(a, t, cv, anLfo(l, LfoDiv), x + 104, 350, 51, 20, nullptr, sync ? C.hot : C.textDim, 9.2f);
    duskx::knobCompact(a, t, cv, anLfo(l, LfoRate), x + 32, 376, 22, "Rate", 48, lCol, false, sync, duskx::fmtRateHz, 9.4f, 8.8f);
    duskx::knobCompact(a, t, cv, anLfo(l, LfoDelay), x + 81.5f, 376, 22, "Fade", 48, 0, false, false, duskx::fmtCompactSec, 9.4f, 8.8f);
    duskx::knobCompact(a, t, cv, anLfo(l, LfoAmt), x + 131, 376, 22, "Amt", 48, lCol, false, false, duskx::fmtBipPct, 9.4f, 8.8f);
    duskx::comboFieldCompact(a, t, cv, anLfo(l, LfoDest), x + 8, 453, 147, 21, "Target", lCol, 9.4f);
    ImGui::PopID();
  }

  // =========================================================================
  // ROW 3: VOICE/UNISON (224) | ARP (156) | MATRIX (268) | FX RACK (384) (y=490..688, h=198)
  // =========================================================================
  // Voice · Glide · Unison (x=12, w=224) — full clear words (Poly/Mono/Legato, Always/Overlap)
  dusk::card(cv, 12, 490, 224, 198);
  dusk::caption(cv, 22, 497, 204, "VOICE · GLIDE · UNISON");
  {
    auto [up0, up1] = dusk::well(cv, 22, 511, 204, 37);
    drawUnisonFan(cv, std::clamp(aival(st, AnUniVoices, 1), 1, 8), aval(st, AnUniDetune, 0.25f), aval(st, AnUniSpread, 0.7f), up0, up1);
  }
  static const char* kPlayPills[3] = {"Poly", "Mono", "Legato"};
  static const char* kGlidePills[2] = {"Always", "Overlap"};
  duskx::segSwitchTone(a, t, cv, AnPlayMode, 22, 552, 204, 19, kPlayPills, 3, C.hot, 9.4f);
  duskx::segSwitchTone(a, t, cv, AnGlideMode, 22, 575, 110, 20, kGlidePills, 2, C.mod, 9.0f);
  duskx::valueBarCompact(a, t, cv, AnVoices, 136, 575, 90, 20, "Voices", C.led, 9.2f,
                         [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });
  duskx::valueBarCompact(a, t, cv, AnGlide, 22, 599, 204, 20, "Glide", C.hot, 9.4f, duskx::fmtCompactSec);
  duskx::knobCompact(a, t, cv, AnUniVoices, 56, 624, 22, "Unison", 62, C.hot, false, false,
                     [](double v) { return std::to_string(static_cast<int>(std::lround(v))) + " V"; }, 9.4f, 9.0f);
  duskx::knobCompact(a, t, cv, AnUniDetune, 124, 624, 22, "Detune", 62, C.mod, false, false, duskx::fmtPct01, 9.4f, 9.0f);
  duskx::knobCompact(a, t, cv, AnUniSpread, 192, 624, 22, "Spread", 62, C.led, false, false, duskx::fmtPct01, 9.4f, 9.0f);

  // Arpeggiator (x=244, w=156)
  const bool arpOn = abval(st, AnArpOn);
  dusk::card(cv, 244, 490, 156, 198);
  dusk::cardTitle(cv, 254, 497, "Arp", arpOn, true, C.led);
  duskx::toggleTone(a, t, cv, AnArpOn, 344, 496, 46, 18, "ON", true, C.hot, 9.0f);
  {
    auto [ap0, ap1] = dusk::well(cv, 254, 518, 136, 38);
    drawArpSpark(cv, arpOn, aival(st, AnArpMode), aival(st, AnArpOct, 1), aval(st, AnArpGate, 0.6f), ap0, ap1);
  }
  duskx::comboFieldCompact(a, t, cv, AnArpMode, 254, 561, 136, 21, "Mode", C.mod, 9.4f);
  duskx::comboFieldCompact(a, t, cv, AnArpDiv, 254, 586, 136, 21, "Rate", C.hot, 9.4f);
  duskx::knobCompact(a, t, cv, AnArpOct, 288, 616, 24, "Octaves", 62, C.mod, false, !arpOn,
                     [](double v) { return std::to_string(static_cast<int>(std::lround(v))) + " oct"; }, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, AnArpGate, 356, 616, 24, "Gate", 62, C.hot, false, !arpOn, duskx::fmtPct01, 9.6f, 9.0f);

  // 4-Slot Mod Matrix (x=408, w=268)
  dusk::card(cv, 408, 490, 268, 198);
  dusk::caption(cv, 418, 498, 248, "MODULATION MATRIX (4 SLOTS)", "SRC \xE2\x86\x92 DST");
  for (int r = 0; r < kAnMatrixRows; ++r) {
    ImGui::PushID(r + 500);
    const float ry = 517.0f + static_cast<float>(r) * 40.5f;
    const bool rowActive = aival(st, anMx(r, 0)) != AsNone && aival(st, anMx(r, 1)) != AdNone;
    dusk::subCard(cv, 418, ry, 248, 35);
    duskx::comboFieldCompact(a, t, cv, anMx(r, 0), 424, ry + 6.5f, 74, 22, nullptr, rowActive ? C.mod : C.textDim, 9.2f);
    drawRightArrow(cv.dl, cv.p(506.0f, ry + 17.5f), cv.d(4.0f), rowActive ? C.textDim : C.textFaint);
    duskx::comboFieldCompact(a, t, cv, anMx(r, 1), 514, ry + 6.5f, 84, 22, nullptr, rowActive ? C.text : C.textDim, 9.2f);
    duskx::valueBarCompact(a, t, cv, anMx(r, 2), 602, ry + 6.5f, 58, 22, "", C.hot, 9.2f, duskx::fmtBipPct, E.purple);
    ImGui::PopID();
  }

  // 4-Stage FX Rack (x=684, w=384)
  dusk::card(cv, 684, 490, 384, 198);
  dusk::caption(cv, 694, 497, 364, "4-STAGE FX RACK", "DRIVE \xE2\x86\x92 CHORUS \xE2\x86\x92 DELAY \xE2\x86\x92 REVERB");
  duskx::valueBarCompact(a, t, cv, AnFxDrive, 694, 513, 196, 22, "Master Drive", C.danger, 9.5f, duskx::fmtPct01);
  {
    auto [dp0, dp1] = dusk::well(cv, 898, 513, 160, 22);
    const float drv = aval(st, AnFxDrive);
    const float dw = dp1.x - dp0.x, dh = dp1.y - dp0.y;
    const float midY = (dp0.y + dp1.y) * 0.5f;
    const double g = 1.0 + drv * 10.0;
    const double norm = 1.0 / std::max(0.01, softClip(g));
    constexpr int N = 36;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double xIn = u * 2.0 - 1.0;
      const double yOut = softClip(xIn * g) * norm;
      pts[i] = ImVec2(dp0.x + cv.d(4.0f) + static_cast<float>(u) * (dw - cv.d(8.0f)), midY - static_cast<float>(yOut) * (dh * 0.38f));
    }
    dusk::glowPoly(cv.dl, pts, N + 1, drv > 0.01f ? C.danger : C.textDim, cv.d(1.3f), C.dark && drv > 0.01f);
    ImGui::PushFont(a.fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(ImVec2(dp0.x + cv.d(5.0f), dp0.y + cv.d(4.5f)), C.textDim, "SAT");
    ImGui::PopFont();
  }

  // Chorus sub-card (x=694, y=541, w=118, h=139)
  {
    const bool on = abval(st, AnChoOn);
    dusk::subCard(cv, 694, 541, 118, 139);
    duskx::toggleTone(a, t, cv, AnChoOn, 700, 546, 106, 19, "CHORUS", true, C.mod, 9.2f);
    duskx::valueBarCompact(a, t, cv, AnChoRate, 700, 570, 106, 22, "Rate", C.mod, 9.2f, duskx::fmtRateHz, 0, !on);
    duskx::valueBarCompact(a, t, cv, AnChoDepth, 700, 595, 106, 22, "Depth", C.mod, 9.2f, duskx::fmtPct01, 0, !on);
    duskx::valueBarCompact(a, t, cv, AnChoMix, 700, 620, 106, 22, "Mix", C.mod, 9.2f, duskx::fmtPct01, 0, !on);
    auto [mp0, mp1] = dusk::well(cv, 700, 646, 106, 28);
    const float mw = mp1.x - mp0.x, cy = (mp0.y + mp1.y) * 0.5f;
    const float amp = (mp1.y - mp0.y) * 0.34f * (0.25f + 0.75f * aval(st, AnChoDepth, 0.5f));
    const float cyc = 1.5f + aval(st, AnChoRate, 0.6f) * 0.7f;
    constexpr int N = 32;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(N);
      pts[i] = ImVec2(mp0.x + cv.d(4.0f) + u * (mw - cv.d(8.0f)), cy - std::sin(u * 6.2831853f * cyc) * amp);
    }
    dusk::glowPoly(cv.dl, pts, N + 1, duskx::dimmedCol(cv, C.mod, !on), cv.d(1.3f), C.dark && on);
  }

  // Delay sub-card (x=818, y=541, w=118, h=139)
  {
    const bool on = abval(st, AnDlyOn);
    dusk::subCard(cv, 818, 541, 118, 139);
    duskx::toggleTone(a, t, cv, AnDlyOn, 824, 546, 106, 19, "DELAY", true, C.hot, 9.2f);
    duskx::comboFieldCompact(a, t, cv, AnDlyDiv, 824, 570, 106, 22, "Time", on ? C.hot : C.textDim, 9.2f);
    duskx::valueBarCompact(a, t, cv, AnDlyFb, 824, 595, 106, 22, "Fdbk", C.hot, 9.2f, duskx::fmtPct01, 0, !on);
    duskx::valueBarCompact(a, t, cv, AnDlyMix, 824, 620, 106, 22, "Mix", C.hot, 9.2f, duskx::fmtPct01, 0, !on);
    auto [mp0, mp1] = dusk::well(cv, 824, 646, 106, 28);
    const float fb = std::clamp(aval(st, AnDlyFb, 0.4f), 0.1f, 0.92f);
    const float mx = std::clamp(aval(st, AnDlyMix, 0.25f), 0.15f, 1.0f);
    const ImU32 bc = duskx::dimmedCol(cv, C.hot, !on);
    const float maxH = (mp1.y - mp0.y) - cv.d(6.0f);
    for (int k = 0; k < 5; ++k) {
      const float bh = std::max(cv.d(2.0f), maxH * (0.45f + 0.55f * mx) * std::pow(fb * 0.85f + 0.12f, static_cast<float>(k)));
      const float bx = mp0.x + cv.d(10.0f + static_cast<float>(k) * 19.0f);
      cv.dl->AddRectFilled(ImVec2(bx, mp1.y - cv.d(3.0f) - bh), ImVec2(bx + cv.d(8.0f), mp1.y - cv.d(3.0f)),
                           theme::withAlpha(bc, 0.86f), cv.d(1.2f));
    }
  }

  // Reverb sub-card (x=942, y=541, w=118, h=139)
  {
    const bool on = abval(st, AnRevOn);
    dusk::subCard(cv, 942, 541, 118, 139);
    duskx::toggleTone(a, t, cv, AnRevOn, 948, 546, 106, 19, "REVERB", true, C.led, 9.2f);
    duskx::valueBarCompact(a, t, cv, AnRevSize, 948, 570, 106, 22, "Size", C.led, 9.2f, duskx::fmtPct01, 0, !on);
    duskx::valueBarCompact(a, t, cv, AnRevDamp, 948, 595, 106, 22, "Damp", C.led, 9.2f, duskx::fmtPct01, 0, !on);
    duskx::valueBarCompact(a, t, cv, AnRevMix, 948, 620, 106, 22, "Mix", C.led, 9.2f, duskx::fmtPct01, 0, !on);
    auto [mp0, mp1] = dusk::well(cv, 948, 646, 106, 28);
    const float mw = mp1.x - mp0.x, mh = (mp1.y - mp0.y) - cv.d(6.0f);
    const float decayK = 0.06f + (1.0f - aval(st, AnRevSize, 0.6f)) * 0.14f + aval(st, AnRevDamp, 0.5f) * 0.05f;
    const ImU32 rc = duskx::dimmedCol(cv, C.led, !on);
    constexpr int N = 28;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(N);
      const float y = std::exp(-static_cast<float>(i) * decayK);
      pts[i] = ImVec2(mp0.x + cv.d(4.0f) + u * (mw - cv.d(8.0f)), mp1.y - cv.d(3.0f) - y * mh);
    }
    dusk::fillUnder(cv.dl, pts, N + 1, mp1.y - cv.d(3.0f), rc, on ? 0.24f : 0.08f, 0.0f, mp0.y + cv.d(3.0f));
    dusk::glowPoly(cv.dl, pts, N + 1, rc, cv.d(1.3f), C.dark && on);
  }

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths
