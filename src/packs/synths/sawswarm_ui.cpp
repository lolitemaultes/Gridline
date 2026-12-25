// Gridline — "synths" pack: Saw Swarm (gl.sawswarm) — K-401 Batch 2 Option A
// ("Supersaw Unison Field & Swarm Lab"), preserving all 95 active real parameters:
//   - Top Master strip: Poly, Bend, Level, Pan + musical badge + live stereo output meter
//   - Row 1 Hero Visualiser Deck: iconic 8-Voice Supersaw Detune & Stereo Fan,
//     Composite Swarm + Hard Sync Wave over paired Amp & Filter ADSR curves,
//     and interactive 4-Mode Filter Bode over animated Gated LFO (Att / Rel) scope
//   - Row 2: 4 Synthesis Cards (Unison/Pitch/Glide + Voice/Amp ADSR,
//     Sub-Saw & Hard Sync + Noise, Filter & Routable Env, Gated LFO)
//   - Row 3: 4-Stage Stereo FX Strip (Chorus, Phaser, Stereo Delay, Reverb)
//   - Row 4: 6-Slot MIDI Modulation Matrix + Arpeggiator & Mod Wheel fader card.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include "synths_common.h"
#include "synths_dusk_ui.h"
#include "va.h"
#include "va_ui.h"
#include "va_voice.h"

namespace gl::packs::synths::va {

namespace {

constexpr float kSwarmW = 1040.0f;
constexpr float kSwarmH = 728.0f;

float sval(const PluginState& st, int k, float def = 0.0f) {
  audit::stateRead(k);
  return k >= 0 && static_cast<size_t>(k) < st.params.size() ? st.params[static_cast<size_t>(k)] : def;
}
int sival(const PluginState& st, int k, int def = 0) { return static_cast<int>(std::lround(sval(st, k, static_cast<float>(def)))); }
bool sbval(const PluginState& st, int k) { return sval(st, k) >= 0.5f; }

std::string fmtDbSigned(double db) {
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f dB", db);
  return b;
}

double swarmFilterDb(int fMode, double hz, double cutoff, double reso, double sr) {
  const int mf = fMode == SfLp24 ? FltLp24 : fMode == SfLp12 ? FltLp12 : fMode == SfBp ? FltBp12 : FltHp12;
  return dsp::gainToDb(MultiFilter::magnitude(mf, hz, cutoff, reso, sr));
}

void drawSwarmFan(const dusk::Canvas& cv, const duskx::ExtColors& E, const PluginState& st, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padL = cv.d(12.0f), padR = cv.d(12.0f), padT = cv.d(19.0f), padB = cv.d(17.0f);
  const float pw = std::max(8.0f, w - padL - padR), ph = std::max(8.0f, h - padT - padB);
  const float cx = p0.x + padL + pw * 0.5f;
  const float baseY = p0.y + padT + ph;

  dusk::dashedLine(cv.dl, ImVec2(cx, p0.y + padT), ImVec2(cx, baseY), C.gridLine, cv.d(2.0f), cv.d(3.0f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, baseY), ImVec2(p0.x + padL + pw, baseY), C.gridLine, cv.d(2.0f), cv.d(3.0f));

  for (float k : {0.35f, 0.70f, 1.0f}) {
    constexpr int kArcN = 28;
    ImVec2 arc[kArcN + 1];
    const float halfW = pw * 0.44f * k;
    for (int i = 0; i <= kArcN; ++i) {
      const float t = static_cast<float>(i) / static_cast<float>(kArcN);
      const float u = t * 2.0f - 1.0f;
      const float ax = cx + u * halfW;
      const float ay = baseY - (1.0f - u * u) * ph * 0.58f * k;
      arc[i] = ImVec2(ax, ay);
    }
    cv.dl->AddPolyline(arc, kArcN + 1, C.gridSub, 0, 1.0f);
  }

  const int uniIdx = std::clamp(sival(st, SwUnison, 0), 0, 3);
  const int voices = 1 << uniIdx;
  const float detune = std::clamp(sval(st, SwUniDetune, 0.25f), 0.0f, 1.0f);
  const float spread = std::clamp(sval(st, SwUniPan, 0.0f), 0.0f, 1.0f);
  const bool octaver = sbval(st, SwOctaver);
  const float subLvl = std::clamp(sval(st, SwSubLevel, 0.0f), 0.0f, 1.0f);
  const int subOctIdx = std::clamp(sival(st, SwSubOct, 4), 0, 8);

  const float effSpread = voices == 1 ? 0.0f : std::max(0.14f, spread * 0.85f + detune * 0.18f);
  for (int i = 0; i < voices; ++i) {
    const float d = voices == 1 ? 0.0f : (2.0f * static_cast<float>(i) / static_cast<float>(voices - 1) - 1.0f);
    const float sx = cx + d * effSpread * (pw * 0.44f);
    const float amp = 1.0f - std::fabs(d) * 0.24f;
    const float topY = baseY - amp * ph * 0.78f;
    const ImU32 col = std::fabs(d) < 0.22f ? C.hot : (std::fabs(d) < 0.58f ? theme::mix(C.hot, C.mod, 0.35f) : C.mod);
    const float bw = cv.d(4.0f);
    cv.dl->AddTriangleFilled(ImVec2(sx - bw, baseY), ImVec2(sx, topY), ImVec2(sx + bw, baseY), theme::withAlpha(col, 0.16f));
    cv.dl->AddLine(ImVec2(sx, baseY), ImVec2(sx, topY), col, cv.d(2.1f));
    dusk::glowDot(cv.dl, ImVec2(sx, topY), cv.d(2.5f), col, C.dark);
    if (octaver) {
      cv.dl->AddCircleFilled(ImVec2(sx, std::max(p0.y + padT + cv.d(2.0f), topY - cv.d(7.0f))), cv.d(1.7f),
                             theme::withAlpha(C.led, 0.82f), 10);
    }
  }

  if (subLvl > 0.005f) {
    const float subH = std::max(cv.d(4.0f), subLvl * ph * 0.68f);
    const float sw = cv.d(4.0f);
    cv.dl->AddRectFilled(ImVec2(cx - sw, baseY - subH), ImVec2(cx + sw, baseY), theme::withAlpha(E.purple, 0.76f), cv.d(2.0f));
    cv.dl->AddRect(ImVec2(cx - sw, baseY - subH), ImVec2(cx + sw, baseY), E.purple, cv.d(2.0f), 0, 1.0f);
  }

  static const char* kSubOctCap[9] = {"SUB -2 OCT", "SUB -1.5", "SUB -1 OCT", "SUB -0.5", "SUB 0 OCT",
                                      "SUB +0.5",   "SUB +1 OCT", "SUB +1.5",  "SUB +2 OCT"};
  const float fsz = cv.font(9.0f);
  char lcap[48], rcap[48];
  if (voices == 1) std::snprintf(lcap, sizeof lcap, "1-VOICE UNISON STEREO FAN");
  else std::snprintf(lcap, sizeof lcap, "%d-VOICE SUPERSAW STEREO FAN", voices);
  std::snprintf(rcap, sizeof rcap, "DET %d%% · SPR %d%%%s%s", static_cast<int>(std::lround(detune * 100.0f)),
                static_cast<int>(std::lround(spread * 100.0f)), octaver ? " · OCT" : "", subLvl > 0.02f ? " + SUB" : "");

  ImGui::PushFont(app().fontMonoBold, fsz);
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(3.0f)), C.textDim, lcap);
  const ImVec2 rsz = ui::TextSizeExact(rcap);
  cv.dl->AddText(ImVec2(p1.x - padR - rsz.x, p0.y + cv.d(3.0f)), C.hot, rcap);
  ImGui::PopFont();

  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const float botLblY = baseY + cv.d(2.5f);
  const int maxCt = std::max(1, static_cast<int>(std::lround(detune * 60.0f)));
  char lct[24], rct[24];
  std::snprintf(lct, sizeof lct, "L (-%dct)", maxCt);
  std::snprintf(rct, sizeof rct, "R (+%dct)", maxCt);
  cv.dl->AddText(ImVec2(p0.x + padL, botLblY), C.mod, lct);
  const ImVec2 ssz = ui::TextSizeExact(kSubOctCap[subOctIdx]);
  cv.dl->AddText(ImVec2(cx - ssz.x * 0.5f, botLblY), subLvl > 0.02f ? E.purple : C.textDim, kSubOctCap[subOctIdx]);
  const ImVec2 rctSz = ui::TextSizeExact(rct);
  cv.dl->AddText(ImVec2(p1.x - padR - rctSz.x, botLblY), C.mod, rct);
  ImGui::PopFont();
}

void drawSwarmWave(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(4.0f), padT = cv.d(14.5f);
  const float cy = p0.y + padT + (h - padT - cv.d(3.0f)) * 0.5f;
  const float amp = std::max(4.0f, (h - padT - cv.d(3.0f)) * 0.41f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));

  const int voices = 1 << std::clamp(sival(st, SwUnison, 0), 0, 3);
  const double detune = sval(st, SwUniDetune, 0.25f);
  const bool syncOn = sbval(st, SwSyncOn);
  const double syncFreq = sval(st, SwSyncFreq);
  const double subLvl = sval(st, SwSubLevel);
  const double subPh = sval(st, SwSubPhase, 1.0f);
  const int subOct = std::clamp(sival(st, SwSubOct, 4), 0, 8);
  const bool subInv = sbval(st, SwSubInvert);
  const bool subSq = sbval(st, SwSubSquare);
  const double noise = sval(st, SwNoise);
  const double subMul = std::clamp(std::pow(2.0, -2.0 + 0.5 * subOct), 0.25, 4.0);

  constexpr int N = 112;
  ImVec2 pts[N + 1];
  const double norm = 1.0 / std::sqrt(static_cast<double>(voices));
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    double sum = 0.0;
    for (int v = 0; v < voices; ++v) {
      const double off = voices == 1 ? 0.0 : (2.0 * v / (voices - 1) - 1.0);
      double ph = std::fmod(u * 2.0 * (1.0 + off * detune * 0.045) + v * 0.13, 1.0);
      if (syncOn) ph = std::fmod(ph * (1.0 + syncFreq * 2.4), 1.0);
      sum += (2.0 * ph - 1.0) * norm * 0.62;
    }
    if (subLvl > 0.005) {
      const double pA = std::fmod(u * 2.0 * subMul, 1.0);
      const double pB = std::fmod(pA + subPh, 1.0);
      const double sA = 2.0 * pA - 1.0, sB = 2.0 * pB - 1.0;
      const double sub = subSq ? 0.5 * (sA - sB) : subInv ? -sB : sB;
      sum += sub * subLvl * 0.45;
    }
    if (noise > 0.005) sum += hashUnit(static_cast<uint32_t>(i * 733 + 19)) * noise * 0.42;
    pts[i] = ImVec2(p0.x + padX + static_cast<float>(u) * (w - padX * 2.0f), cy - static_cast<float>(std::tanh(sum * 1.15)) * amp);
  }
  dusk::fillUnder(cv.dl, pts, N + 1, cy, C.hot, 0.24f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, pts, N + 1, C.hot, cv.d(1.5f), C.dark);

  const float fsz = cv.font(9.0f);
  char rbuf[32];
  std::snprintf(rbuf, sizeof rbuf, "%s %d%% · NSE %d%%", syncOn ? "SYNC" : "SAW",
                static_cast<int>(std::lround(syncFreq * 100.0)), static_cast<int>(std::lround(noise * 100.0)));
  ImGui::PushFont(app().fontMonoBold, fsz);
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(2.0f)), C.textDim, "SWARM + HARD SYNC WAVE");
  const ImVec2 rsz = ui::TextSizeExact(rbuf);
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - rsz.x, p0.y + cv.d(2.0f)), C.mod, rbuf);
  ImGui::PopFont();
}

void drawGatedLfoScope(const dusk::Canvas& cv, const PluginState& st, ImVec2 p0, ImVec2 p1) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(4.0f), padT = cv.d(15.0f);
  const float cy = p0.y + padT + (h - padT - cv.d(3.0f)) * 0.5f;
  const float amp = std::max(4.0f, (h - padT - cv.d(3.0f)) * 0.40f);
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, cy), ImVec2(p1.x - padX, cy), C.gridLine, cv.d(2.0f), cv.d(3.0f));

  const int shape = std::clamp(sival(st, SwLfoShape), 0, 3);
  const float speed = std::clamp(sval(st, SwLfoSpeed, 0.5f), 0.0f, 1.0f);
  const bool sync = sbval(st, SwLfoSync);
  const float att = std::clamp(sval(st, SwLfoAttack), 0.0f, 1.0f);
  const float rel = std::clamp(sval(st, SwLfoRelease, 1.0f), 0.0f, 1.0f);
  const bool inv = sbval(st, SwLfoInvert);
  const float amt = std::clamp(sval(st, SwLfoAmt), 0.0f, 1.0f);
  const int dest = std::clamp(sival(st, SwLfoDest), 0, 6);

  const float cycles = 2.0f + speed * 3.5f;
  const float attSpan = std::max(0.05f, att * 0.45f);
  const float relSpan = std::max(0.06f, rel * 0.40f);
  const float relStart = std::max(attSpan + 0.15f, 1.0f - relSpan);
  const float sign = inv ? -1.0f : 1.0f;

  constexpr int N = 80;
  ImVec2 pts[N + 1], envPts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(N);
    const float ga = att < 0.01f ? 1.0f : std::min(1.0f, u / attSpan);
    const float gr = u > relStart ? std::max(0.05f, 1.0f - (u - relStart) / std::max(0.05f, 1.0f - relStart)) : 1.0f;
    const float gate = ga * gr;
    const float ph = std::fmod(u * cycles, 1.0f);
    float raw = 0.0f;
    switch (shape) {
      case SsSaw: raw = 2.0f * ph - 1.0f; break;
      case SsSquare: raw = ph < 0.5f ? 0.9f : -0.9f; break;
      case SsRandom: raw = static_cast<float>(hashUnit(static_cast<uint32_t>(u * cycles) * 2654435761u ^ 0x77u)); break;
      default: raw = 1.0f - 4.0f * std::fabs(ph - 0.5f); break;
    }
    const float px = p0.x + padX + u * (w - padX * 2.0f);
    const float effAmp = amp * (0.35f + 0.65f * amt);
    pts[i] = ImVec2(px, cy - sign * raw * gate * effAmp);
    envPts[i] = ImVec2(px, cy - gate * effAmp);
  }
  for (int i = 0; i < N; i += 2)
    cv.dl->AddLine(envPts[i], envPts[i + 1], theme::withAlpha(C.textDim, 0.48f), 1.0f);
  dusk::glowPoly(cv.dl, pts, N + 1, C.led, cv.d(1.5f), C.dark);


  static const char* kShp[4] = {"TRI", "SAW", "SQR", "RND"};
  static const char* kDst[7] = {"CUT", "SYNC", "SUB", "PTCH", "NSE", "LVL", "PAN"};
  char rbuf[40];
  std::snprintf(rbuf, sizeof rbuf, "%s · %s · -> %s", kShp[shape], sync ? "SYNC" : "FREE", kDst[dest]);
  const float fsz = cv.font(9.0f);
  ImGui::PushFont(app().fontMonoBold, fsz);
  cv.dl->AddText(ImVec2(p0.x + cv.d(6.0f), p0.y + cv.d(2.0f)), C.textDim, "GATED LFO (ATT / REL)");
  const ImVec2 rsz = ui::TextSizeExact(rbuf);
  cv.dl->AddText(ImVec2(p1.x - cv.d(6.0f) - rsz.x, p0.y + cv.d(2.0f)), C.led, rbuf);
  ImGui::PopFont();
}

}  // namespace

void drawSawSwarmEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID("gl.sawswarm");
  const dusk::Canvas cv = dusk::begin(width, kSwarmW, kSwarmH);
  const auto& C = cv.c;
  const duskx::ExtColors E = duskx::extColors(cv);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;

  // =========================================================================
  // TOP MASTER STRIP (y=8..38, h=30): Poly, Bend, Level, Pan + Meter
  // =========================================================================
  dusk::card(cv, 12, 8, 1016, 30);
  dusk::caption(cv, 22, 18, 340, "MASTER");  // B2: the header names the plugin; this strip is its master row
  static const char* kBendShort[12] = {"Off", "1 st", "2 st", "3 st", "4 st", "5 st", "6 st", "7 st", "8 st", "9 st", "10 st", "12 st"};
  duskx::comboFieldCompact(a, t, cv, SwPoly, 396, 12, 80, 22, "Poly", C.led, 9.6f);
  duskx::comboFieldCompact(a, t, cv, SwBendRange, 484, 12, 90, 22, "Bend", C.mod, 9.6f, kBendShort);
  duskx::valueBarCompact(a, t, cv, SwLevel, 582, 12, 124, 22, "Level", C.hot, 9.6f, fmtDbSigned, E.purple);
  duskx::valueBarCompact(a, t, cv, SwPan, 714, 12, 98, 22, "Pan", C.mod, 9.6f, duskx::fmtPanShort);
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 999, 12, 10, 22, outDb, false, 48.0f);  // the output meter (one bar: the tap is mono), the fields' height

  // =========================================================================
  // ROW 1: HERO VISUALISER DECK (y=44..206, h=162)
  // =========================================================================
  // 1. Iconic 8-Voice Supersaw Detune & Stereo Pan Fan (x=12, w=390)
  dusk::card(cv, 12, 44, 390, 162, true);
  {
    auto [fp0, fp1] = dusk::well(cv, 22, 53, 370, 144);
    drawSwarmFan(cv, E, st, fp0, fp1);
  }

  // 2. Swarm + Hard Sync Wave & Dual Mini Envelopes (x=410, w=314)
  dusk::card(cv, 410, 44, 314, 162);
  {
    auto [wp0, wp1] = dusk::well(cv, 420, 53, 294, 70);
    drawSwarmWave(cv, st, wp0, wp1);
  }
  {
    auto [ap0, ap1] = dusk::well(cv, 420, 129, 144, 68);
    duskx::drawAdsrCurve(cv, ap0, ap1, sval(st, SwAmpA), sval(st, SwAmpD, 1.0f), sval(st, SwAmpS, 1.0f), sval(st, SwAmpR), C.hot,
                         "AMP ADSR", 2.2f, 17.0f);
  }
  {
    static const char* kEgCap[4] = {"FLT ENV \xE2\x86\x92 CUT", "FLT ENV \xE2\x86\x92 SYNC", "FLT ENV \xE2\x86\x92 SUB", "FLT ENV \xE2\x86\x92 PTCH"};
    const int ed = std::clamp(sival(st, SwEgDest), 0, 3);
    auto [ep0, ep1] = dusk::well(cv, 570, 129, 144, 68);
    duskx::drawAdsrCurve(cv, ep0, ep1, sval(st, SwEgA), sval(st, SwEgD, 1.0f), sval(st, SwEgS, 1.0f), sval(st, SwEgR, 1.0f), C.mod,
                         kEgCap[ed], 2.2f, 17.0f);
  }

  // 3. Interactive 4-Mode Filter Bode & Animated Gated LFO Scope (x=732, w=296)
  dusk::card(cv, 732, 44, 296, 162);
  {
    auto [bp0, bp1] = dusk::well(cv, 742, 53, 276, 80);
    const int fMode = std::clamp(sival(st, SwFltMode), 0, 3);
    const double cutNorm = std::clamp(static_cast<double>(sval(st, SwCutoff, 1.0f)), 0.0, 1.0);
    const double reso = std::clamp(static_cast<double>(sval(st, SwReso)), 0.0, 1.0);
    const double fc = cutoffHz(cutNorm);
    const double egAmt = sval(st, SwEgAmt);
    const bool envToCut = sival(st, SwEgDest) == SeCutoff && egAmt > 0.01;
    const double envFc = cutoffHz(std::clamp(cutNorm + egAmt, 0.0, 1.0));
    auto magFn = [&](double hz) { return swarmFilterDb(fMode, hz, fc, reso, sr); };
    auto envFn = [&](double hz) { return swarmFilterDb(fMode, hz, envFc, reso, sr); };
    duskx::drawFilterBodeCurve(cv, bp0, bp1, magFn, envFn, envToCut, fc, C.hot, C.mod, true);

    dusk::graphDrag(a, t, "##sw_flt_bode", bp0, bp1, SwCutoff, SwReso, "Filter response: drag sideways for cutoff, up or down for resonance");
  }
  {
    auto [lp0, lp1] = dusk::well(cv, 742, 139, 276, 58);
    drawGatedLfoScope(cv, st, lp0, lp1);
  }

  // =========================================================================
  // ROW 2: 4 SYNTHESIS CARDS (y=214..444, h=230)
  // =========================================================================
  // Card 1: Unison · Pitch · Glide + Voice & Amp ADSR (x=12, w=264)
  dusk::card(cv, 12, 214, 264, 230);
  {
    static const char* kUniCap[4] = {"1 VOICE", "2 VOICES", "4 VOICES", "8 VOICES"};
    const int ui = std::clamp(sival(st, SwUnison), 0, 3);
    dusk::caption(cv, 22, 221, 244, "UNISON · PITCH · GLIDE", kUniCap[ui], C.hot);
  }
  static const char* kUniPills[4] = {"Off", "2V", "4V", "8V"};
  duskx::segSwitchTone(a, t, cv, SwUnison, 22, 236, 132, 19, kUniPills, 4, C.hot, 9.2f);
  // K-542/544: worded switch faces (names were cut beside pairs), a group gap apart
  duskx::toggleTone(a, t, cv, SwOctaver, 162, 236, 46, 19, "Oct", false, C.hot, 9.0f);
  duskx::toggleTone(a, t, cv, SwUniRetrig, 216, 236, 50, 19, "Retrig", false, C.hot, 9.0f);
  duskx::knobCompact(a, t, cv, SwUniDetune, 50, 262, 23, "Detune", 58, C.hot, true, false, duskx::fmtPct01, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, SwUniPan, 112, 262, 23, "Spread", 58, C.mod, false, false, duskx::fmtPct01, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, SwTranspose, 174, 262, 23, "Transp", 58, 0, false, false, duskx::fmtSt, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, SwFine, 236, 262, 23, "Fine", 58, 0, false, false, duskx::fmtCt, 9.6f, 9.0f);
  duskx::rule(cv, 22, 317, 244);
  dusk::caption(cv, 22, 322, 244, "VOICE · GLIDE · AMP ADSR");
  // K-542/544: worded switch faces (names were cut beside pairs), a group gap apart
  dusk::voiceModeBar(a, t, cv, SwMono, -1, 22, 336, 96, 19, C.hot, 9.0f);  // K-544 (user 12-18): Poly | Mono, one joined bar
  duskx::toggleTone(a, t, cv, SwGlideStatic, 126, 336, 72, 19, "Const Time", false, C.mod, 8.8f);
  duskx::toggleTone(a, t, cv, SwGlideHeld, 206, 336, 60, 19, "Legato", false, C.mod, 9.0f);
  duskx::valueBarCompact(a, t, cv, SwGlide, 22, 359, 244, 21, "Glide", C.hot, 9.4f, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwAmpA, 50, 385, 22, "Amp A", 58, C.hot, false, false, duskx::fmtPct01, 9.4f, 8.8f);
  duskx::knobCompact(a, t, cv, SwAmpD, 112, 385, 22, "Amp D", 58, C.hot, false, false, duskx::fmtPct01, 9.4f, 8.8f);
  duskx::knobCompact(a, t, cv, SwAmpS, 174, 385, 22, "Amp S", 58, C.hot, false, false, duskx::fmtPct01, 9.4f, 8.8f);
  duskx::knobCompact(a, t, cv, SwAmpR, 236, 385, 22, "Amp R", 58, C.hot, false, false, duskx::fmtPct01, 9.4f, 8.8f);

  // Card 2: Sub-Saw & Hard Sync + Noise (x=284, w=230)
  dusk::card(cv, 284, 214, 230, 230);
  {
    static const char* kSubBadge[9] = {"SUB -2 OCT", "SUB -1.5", "SUB -1 OCT", "SUB -0.5", "SUB 0 OCT",
                                       "SUB +0.5",   "SUB +1 OCT", "SUB +1.5",  "SUB +2 OCT"};
    const int si = std::clamp(sival(st, SwSubOct, 4), 0, 8);
    dusk::caption(cv, 294, 221, 210, "SUB-SAW & HARD SYNC", kSubBadge[si], E.purple);
  }
  // K-542/544: worded switch faces (names were cut beside pairs), a group gap apart
  duskx::toggleTone(a, t, cv, SwSubRetrig, 294, 236, 64, 19, "Restart", false, E.purple, 9.0f);
  duskx::toggleTone(a, t, cv, SwSubInvert, 366, 236, 65, 19, i18n::tr(C_("flip", "Invert")), false, E.purple, 9.0f);
  duskx::toggleTone(a, t, cv, SwSubSquare, 439, 236, 65, 19, "Square", false, E.purple, 9.0f);
  duskx::knobCompact(a, t, cv, SwSubLevel, 329, 264, 24, "Sub Lvl", 66, E.purple, false, false, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwSubPhase, 399, 264, 24, "Phase", 66, E.purple, false, false, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwSubDetune, 469, 264, 24, "Detune", 66, C.mod, false, false, duskx::fmtPct01);
  duskx::rule(cv, 294, 326, 210);
  dusk::caption(cv, 294, 332, 210, "HARD SYNC & NOISE");
  duskx::toggleTone(a, t, cv, SwSyncOn, 294, 350, 90, 22, "Sync", true, C.hot, 9.2f);
  duskx::comboFieldCompact(a, t, cv, SwSubOct, 392, 350, 112, 22, "Sub Oct", E.purple, 9.2f);  // K-544: 8 px from Sync On
  const bool syncOn = sbval(st, SwSyncOn);
  duskx::knobCompact(a, t, cv, SwSyncFreq, 346, 383, 24, "Sync Freq", 84, C.hot, false, !syncOn, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwNoise, 450, 383, 24, "Noise", 84, C.textDim, false, false, duskx::fmtPct01);

  // Card 3: Filter & Routable Env (x=522, w=256)
  dusk::card(cv, 522, 214, 256, 230);
  static const char* kFltPills[4] = {"LP24", "LP12", "BP", "HP"};
  dusk::caption(cv, 532, 221, 236, "FILTER & ROUTABLE ENV", kFltPills[std::clamp(sival(st, SwFltMode), 0, 3)]);
  duskx::segSwitchTone(a, t, cv, SwFltMode, 532, 236, 236, 20, kFltPills, 4, C.hot, 9.4f);
  duskx::knobCompact(a, t, cv, SwCutoff, 560, 264, 24, "Cutoff", 56, C.hot, true, false, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwReso, 620, 264, 24, "Reso", 56, C.hot, false, false, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwKeyTrk, 680, 264, 24, "Key Trk", 56, C.led, false, false, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwVelTrk, 740, 264, 24, "Vel Trk", 56, C.mod, false, false, duskx::fmtPct01);
  duskx::rule(cv, 532, 326, 236);
  dusk::caption(cv, 532, 332, 236, "FILTER / MOD ENVELOPE");
  static const char* kEgShort[4] = {"Cutoff", "Sync Freq", "Sub Phase", "Pitch"};
  duskx::comboFieldCompact(a, t, cv, SwEgDest, 532, 349, 132, 22, "Target", C.mod, 9.4f, kEgShort);
  duskx::valueBarCompact(a, t, cv, SwEgAmt, 670, 349, 98, 22, "Amt", C.mod, 9.4f, duskx::fmtPct01);
  duskx::knobCompact(a, t, cv, SwEgA, 560, 381, 22, "Env A", 56, C.mod, false, false, duskx::fmtPct01, 9.4f, 8.8f);
  duskx::knobCompact(a, t, cv, SwEgD, 620, 381, 22, "Env D", 56, C.mod, false, false, duskx::fmtPct01, 9.4f, 8.8f);
  duskx::knobCompact(a, t, cv, SwEgS, 680, 381, 22, "Env S", 56, C.mod, false, false, duskx::fmtPct01, 9.4f, 8.8f);
  duskx::knobCompact(a, t, cv, SwEgR, 740, 381, 22, "Env R", 56, C.mod, false, false, duskx::fmtPct01, 9.4f, 8.8f);

  // Card 4: Gated LFO (x=786, w=242)
  dusk::card(cv, 786, 214, 242, 230);
  const bool lfoSync = sbval(st, SwLfoSync);
  dusk::caption(cv, 796, 221, 222, "GATED LFO", lfoSync ? "TEMPO SYNC" : "FREE RATE");
  static const char* kLfoPills[4] = {"Tri", "Saw", "Sqr", "Rnd"};
  duskx::segSwitchTone(a, t, cv, SwLfoShape, 796, 236, 222, 20, kLfoPills, 4, C.led, 9.4f);
  // K-542/544: worded switch faces (names were cut beside pairs), a group gap apart
  duskx::toggleTone(a, t, cv, SwLfoSync, 796, 264, 68, 20, "Sync", false, C.led, 9.0f);
  duskx::toggleTone(a, t, cv, SwLfoRetrig, 872, 264, 68, 20, "Retrig", false, C.led, 9.0f);
  duskx::toggleTone(a, t, cv, SwLfoInvert, 948, 264, 70, 20, i18n::tr(C_("flip", "Invert")), false, C.led, 9.0f);
  duskx::knobCompact(a, t, cv, SwLfoSpeed, 822, 297, 24, "Speed", 53, C.led, false, false, duskx::fmtPct01, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, SwLfoAttack, 878, 297, 24, "Attack", 53, C.led, false, false, duskx::fmtPct01, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, SwLfoRelease, 934, 297, 24, "Release", 53, C.led, false, false, duskx::fmtPct01, 9.6f, 9.0f);
  duskx::knobCompact(a, t, cv, SwLfoAmt, 990, 297, 24, "Amount", 53, C.hot, false, false, duskx::fmtPct01, 9.6f, 9.0f);
  duskx::comboFieldCompact(a, t, cv, SwLfoDest, 796, 371, 222, 23, "LFO Target", C.led, 9.6f);
  {
    char gbuf[36];
    std::snprintf(gbuf, sizeof gbuf, "Att %d%% · Rel %d%%", static_cast<int>(std::lround(sval(st, SwLfoAttack) * 100.0f)),
                  static_cast<int>(std::lround(sval(st, SwLfoRelease, 1.0f) * 100.0f)));
    dusk::readout(cv, 796, 403, 222, 23, "Gate Env", gbuf, sval(st, SwLfoAmt), C.led, false, C.textDim);
  }

  // =========================================================================
  // ROW 3: 4-STAGE STEREO FX STRIP (y=452..574, h=122)
  // =========================================================================
  dusk::card(cv, 12, 452, 1016, 122);

  // Chorus (x=22, w=156, 4 params)
  {
    const bool on = sbval(st, SwChoOn);
    dusk::subCard(cv, 22, 462, 156, 102);
    duskx::toggleTone(a, t, cv, SwChoOn, 28, 468, 144, 19, "CHORUS", true, C.mod, 9.2f);
    const int ps[3] = {SwChoDepth, SwChoRate, SwChoMix};
    static const char* ls[3] = {"Depth", "Rate", "Mix"};
    for (int i = 0; i < 3; ++i)
      duskx::knobCompact(a, t, cv, ps[i], 50.0f + static_cast<float>(i) * 50.0f, 495, 24, ls[i], 48, C.mod, false, !on,
                         duskx::fmtPct01, 9.5f, 9.0f);
  }

  // Phaser (x=186, w=244, 6 params)
  {
    const bool on = sbval(st, SwPhOn);
    dusk::subCard(cv, 186, 462, 244, 102);
    duskx::toggleTone(a, t, cv, SwPhOn, 192, 468, 232, 19, "PHASER", true, E.purple, 9.2f);
    const int ps[5] = {SwPhCenter, SwPhRate, SwPhDepth, SwPhFb, SwPhMix};
    static const char* ls[5] = {"Center", "Rate", "Depth", "Fdbk", "Mix"};
    for (int i = 0; i < 5; ++i)
      duskx::knobCompact(a, t, cv, ps[i], 214.0f + static_cast<float>(i) * 47.0f, 495, 22, ls[i], 45, E.purple, false, !on,
                         duskx::fmtPct01, 9.2f, 8.8f);
  }

  // Stereo Delay (x=438, w=362, 8 params)
  {
    const bool on = sbval(st, SwDlyOn);
    dusk::subCard(cv, 438, 462, 362, 102);
    duskx::toggleTone(a, t, cv, SwDlyOn, 444, 468, 350, 19, "STEREO DELAY (L/R · DAMP)", true, C.hot, 9.2f);
    const int ps[7] = {SwDlyL, SwDlyR, SwDlyFb, SwDlyDepth, SwDlyLoCut, SwDlyHiCut, SwDlyMix};
    static const char* ls[7] = {"Left", "Right", "Fdbk", "Depth", "LoCut", "HiCut", "Mix"};
    for (int i = 0; i < 7; ++i)
      duskx::knobCompact(a, t, cv, ps[i], 467.0f + static_cast<float>(i) * 50.5f, 495, 22, ls[i], 48, C.hot, false, !on,
                         duskx::fmtPct01, 9.2f, 8.8f);
  }

  // Reverb (x=808, w=210, 5 params)
  {
    const bool on = sbval(st, SwRevOn);
    dusk::subCard(cv, 808, 462, 210, 102);
    duskx::toggleTone(a, t, cv, SwRevOn, 814, 468, 198, 19, "REVERB", true, C.led, 9.2f);
    const int ps[4] = {SwRevDecay, SwRevHiCut, SwRevDamp, SwRevMix};
    static const char* ls[4] = {"Decay", "HiCut", "Damp", "Mix"};
    for (int i = 0; i < 4; ++i)
      duskx::knobCompact(a, t, cv, ps[i], 838.0f + static_cast<float>(i) * 50.0f, 495, 24, ls[i], 48, C.led, false, !on,
                         duskx::fmtPct01, 9.5f, 9.0f);
  }

  // =========================================================================
  // ROW 4: 6-SLOT MIDI MOD MATRIX (718) + ARP & MOD WHEEL (290) (y=582..720, h=138)
  // =========================================================================
  dusk::card(cv, 12, 582, 718, 138);
  dusk::caption(cv, 22, 590, 698, "MODULATION MATRIX");
  static const char* const* kShortSrcs = []() {
    static std::string storage[kSwSources];
    static const char* ptrs[kSwSources];
    storage[0] = "Off";
    storage[1] = "Vel";
    storage[2] = "After";
    storage[3] = "Pitch";
    for (int i = 0; i < kSwCcCount; ++i) storage[4 + i] = "CC " + std::to_string(kSwCc[i]);
    for (int i = 0; i < kSwSources; ++i) ptrs[i] = storage[i].c_str();
    return ptrs;
  }();
  for (int m = 0; m < kSwModSlots; ++m) {
    ImGui::PushID(m + 600);
    const int col = m % 3, row = m / 3;
    const float mx = 22.0f + static_cast<float>(col) * 235.0f;
    const float my = 610.0f + static_cast<float>(row) * 52.0f;
    const bool active = sival(st, SwModSrc1 + m) != 0;
    dusk::subCard(cv, mx, my, 227, 44);
    duskx::comboFieldCompact(a, t, cv, SwModSrc1 + m, mx + 6, my + 10.5f, 56, 23, nullptr, active ? C.mod : C.textDim, 9.2f, kShortSrcs);
    duskx::valueBarCompact(a, t, cv, SwModAmt1 + m, mx + 66, my + 10.5f, 54, 23, "", C.hot, 9.2f, duskx::fmtBipPct, E.purple, !active);
    duskx::comboFieldCompact(a, t, cv, SwModDest1 + m, mx + 124, my + 10.5f, 97, 23, nullptr, active ? C.text : C.textDim, 9.2f);
    ImGui::PopID();
  }

  // Arpeggiator + Mod Wheel Card (x=738, w=290)
  const bool arpOn = sbval(st, SwArpOn);
  dusk::card(cv, 738, 582, 290, 138);
  // (coordinator review: one enable, the section's compact Off | On at the right of the arp column's title row; the two
  // columns' titles in the pack's caption style; no status dot, no badge dressed as a button)
  (void)arpOn;
  dusk::caption(cv, 748, 589, 110, "ARPEGGIATOR");
  duskx::toggleTone(a, t, cv, SwArpOn, 862, 586, 60, 19, "On", true, C.hot, 9.2f);
  dusk::caption(cv, 946, 589, 72, "MOD WHEEL");
  duskx::comboFieldCompact(a, t, cv, SwArpMode, 748, 616, 174, 23, "Mode", C.mod, 9.6f);
  duskx::comboFieldCompact(a, t, cv, SwArpRange, 748, 645, 174, 23, "Range", C.hot, 9.6f);
  duskx::comboFieldCompact(a, t, cv, SwArpSync, 748, 674, 174, 23, "Step", C.led, 9.6f);
  // Generous bottom margin above card rim (track 614..672, "MW" 676..687, "42%" 689..700, rim 720 = 20px clear!)
  duskx::vFader(a, t, cv, SwModWheel, 970, 614, 58, "MW", 48, C.hot, false, duskx::fmtPct01, 9.4f, 9.0f);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths::va
