// Gridline — instrument editors for the built-in synths and drum engines:
//   Kick / Snare    → K-401 Batch 6 Dusk Grid Option A (Unified 800 px Core Drum Suite)
//   Hat / Clap      → K-401 Batch 6 Dusk Grid Option A (same 800 px drum suite)
//   Pluck           → K-401 Batch 8 Dusk Grid Option A
//   Acid Bass       → bass-line panel (700 wide: main wheel row, tweaks / distortion, 16-step sequencer)
// FM Synth, Sampler, Granular and MIDI Out live in PluginEditorsFlSynth2.cpp.
#include "DuskGridUi.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsFlSynth.h"
#include <array>
#include "../engine/Dsp.h"
#include "../engine/DrumModels.h"
#include "DuskGridUi.h"
#include "KeyGlide.h"
#include "KeyLight.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace gl {

using namespace pp;

bool drawFlSynthEditor2(App& a, const PluginTarget& t, float width);  // PluginEditorsFlSynth2.cpp

namespace {

using namespace ed;
using namespace flsyn;

// ==== K-401 Dusk Grid Core Drum Synths (Unified 800 px Suite: Kick & Snare Option A) ====
// Every colour derives strictly from theme::pal() and theme::litRole(theme::role::k*)
// so both Studio Dark and Studio Light render crisply with zero hardcoded colour literals.

struct DrumTones {
  ImU32 hot = 0;        // Amber: primary pitch / body / impact
  ImU32 amberSoft = 0;  // Warm amber-orange: secondary body shaping
  ImU32 mod = 0;        // Cyan: sub / wire noise / filters
  ImU32 led = 0;        // Lime LED: decay envelopes / master output
  ImU32 rose = 0;       // Coral rose: transient click / tanh drive / tilt
  ImU32 violet = 0;     // Violet: organic variation / harmonics / ring / vel->tone
  ImU32 neutral = 0;    // Crisp neutral: pan
};

DrumTones drumTones(const dusk::Palette& C) {
  DrumTones t;
  t.hot = C.hot;
  t.amberSoft = theme::litRole(theme::role::kSlip);
  t.mod = C.mod;
  t.led = C.led;
  t.rose = theme::mix(theme::litRole(theme::role::kLfo[7]), C.danger, 0.28f);
  t.violet = theme::mix(theme::litRole(theme::role::kLfo[0]), theme::litRole(theme::role::kSlice), 0.35f);
  t.neutral = theme::mix(C.textDim, C.text, 0.35f);
  return t;
}

std::string drumFmtHz(double hz) {
  char b[24];
  if (hz >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return std::string(b);
}

std::string drumFmtMs(double sec) {
  const double ms = sec * 1000.0;
  char b[24];
  if (ms >= 999.5) std::snprintf(b, sizeof b, "%.2f s", sec);
  else if (ms < 0.05) std::snprintf(b, sizeof b, "0 ms");
  else if (ms < 10.0) std::snprintf(b, sizeof b, "%.1f ms", ms);
  else std::snprintf(b, sizeof b, "%.0f ms", ms);
  return std::string(b);
}

std::string drumFmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return std::string(b);
}

std::string drumFmtSignedPct(double v) {
  const int p = static_cast<int>(std::lround(v * 100.0));
  char b[16];
  if (p == 0) std::snprintf(b, sizeof b, "0%%");
  else std::snprintf(b, sizeof b, "%+d%%", p);
  return std::string(b);
}

std::string drumFmtSt(double st) {
  char b[16];
  if (std::fabs(st - std::round(st)) < 0.05) std::snprintf(b, sizeof b, "%.0f st", std::round(st));
  else std::snprintf(b, sizeof b, "%.1f st", st);
  return std::string(b);
}

std::string drumFmtDb(double db) {
  char b[16];
  if (std::fabs(db) < 0.05) std::snprintf(b, sizeof b, "0.0 dB");
  else std::snprintf(b, sizeof b, "%+.1f dB", db);
  return std::string(b);
}

std::string drumFmtPan(double p) {
  const int v = static_cast<int>(std::lround(p * 100.0));
  char b[16];
  if (std::abs(v) < 2) std::snprintf(b, sizeof b, "C");
  else if (v < 0) std::snprintf(b, sizeof b, "L%d", -v);
  else std::snprintf(b, sizeof b, "R%d", v);
  return std::string(b);
}

// ---- The drum suite's header: the drum's name, a small audition keyboard and the output meter.
// The keys only preview: a press plays the channel's drum live (the key sets the pitch, a press
// higher on the key plays softer, lower plays harder) and nothing is written to the song.
constexpr float kDrumHeadY = 8.0f, kDrumHeadH = 44.0f;  // the header card on the 800-wide grid
constexpr int kDrumKeysLow = 48;                          // C3 .. C6: 22 white keys
constexpr int kDrumKeysWhites = 22;
constexpr int kDrumKeysRoot = 60;  // the note a drum plays at its own pitch

float drumKeyVelocity(float y01) { return std::clamp(0.30f + 0.70f * y01, 0.30f, 1.0f); }

void drumAuditionKeys(App& a, const PluginTarget& t, const dusk::Canvas& cv, float x, float y, float w, float h, ImU32 accent) {
  const auto& C = cv.c;
  const auto& P = theme::pal();
  static constexpr int kWOff[7] = {0, 2, 4, 5, 7, 9, 11};
  static constexpr bool kBAfter[7] = {true, true, false, true, true, true, false};
  auto whiteNote = [](int wi) { return kDrumKeysLow + (wi / 7) * 12 + kWOff[wi % 7]; };

  const ImVec2 kp0 = cv.p(x, y), kp1 = cv.p(x + w, y + h);
  const float kw = kp1.x - kp0.x, kh = kp1.y - kp0.y;
  const float ww = kw / static_cast<float>(kDrumKeysWhites);
  const float bw = ww * 0.60f, bh = kh * 0.60f;

  ImGui::SetCursorScreenPos(kp0);
  ImGui::PushID("drum_keys");
  ImGui::InvisibleButton("##drum_keys", ImVec2(kw, kh));
  const bool hov = ImGui::IsItemHovered();
  const bool act = ImGui::IsItemActive();
  const ImVec2 mp = ImGui::GetIO().MousePos;
  int hoverNote = -1;
  float vel = 0.85f;
  if (hov || act) {
    vel = drumKeyVelocity((mp.y - kp0.y) / std::max(1.0f, kh));
    if (mp.x >= kp0.x && mp.x < kp1.x && mp.y >= kp0.y && mp.y < kp1.y) {
      for (int i = 0; i + 1 < kDrumKeysWhites && hoverNote < 0; ++i) {
        if (!kBAfter[i % 7]) continue;
        const float bx = kp0.x + static_cast<float>(i + 1) * ww - bw * 0.5f;
        if (mp.x >= bx && mp.x < bx + bw && mp.y < kp0.y + bh) hoverNote = whiteNote(i) + 1;
      }
      if (hoverNote < 0) hoverNote = whiteNote(std::clamp(static_cast<int>((mp.x - kp0.x) / ww), 0, kDrumKeysWhites - 1));
    }
  }
  // One sounding key for the four drum editors' keyboards (as the other editors' keyboards share one).
  static keyglide::Held drumHeld;
  const int playing = keyglide::followItem(a, t.isChannel() ? t.owner : kNoId, hoverNote, drumHeld, vel);
  keyglide::devNote("drumkeys", kp0, kp1, kDrumKeysLow, kDrumKeysWhites, playing);
  const keylight::ChannelLights* chLit = t.isChannel() ? keylight::lights(a, t.owner) : nullptr;

  const ImU32 kWhiteTop = C.dark ? theme::mix(P.surface800, P.surface700, 0.55f) : theme::mix(P.surface800, P.paper, 0.78f);
  const ImU32 kWhiteBot = C.dark ? theme::mix(P.surface900, P.surface800, 0.62f) : theme::mix(P.surface800, P.paper, 0.52f);
  const ImU32 kBlackTop = C.dark ? P.surface950 : theme::mix(P.surface600, P.ink, 0.70f);
  const ImU32 kBlackBot = C.dark ? P.field : theme::mix(P.surface600, P.ink, 0.85f);
  cv.dl->AddRectFilled(kp0, kp1, C.wellBg, cv.d(3.0f));
  auto litOf = [&](int note) { return (act && note == playing) ? 1.0f : chLit ? chLit->key(note) : 0.0f; };

  for (int i = 0; i < kDrumKeysWhites; ++i) {
    const int note = whiteNote(i);
    const float x0 = kp0.x + static_cast<float>(i) * ww;
    const ImVec2 a0(x0 + 0.8f, kp0.y + 0.5f), a1(x0 + ww - 0.8f, kp1.y - 0.5f);
    const float lit = litOf(note);
    if (lit > 0.02f) {
      dusk::vgradRect(cv.dl, a0, a1, theme::mix(kWhiteTop, accent, 0.34f * lit), theme::mix(kWhiteBot, accent, 0.50f * lit), cv.d(2.0f));
      cv.dl->AddRect(a0, a1, theme::withAlpha(accent, 0.85f * lit), cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 1.3f);
    } else {
      const bool h = note == hoverNote;
      dusk::vgradRect(cv.dl, a0, a1, h ? theme::mix(kWhiteTop, accent, 0.14f) : kWhiteTop, h ? theme::mix(kWhiteBot, accent, 0.10f) : kWhiteBot,
                      cv.d(2.0f));
      cv.dl->AddRect(a0, a1, C.wellBorder, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 0.8f);
    }
    if (note == kDrumKeysRoot) {  // the drum's own pitch: a small mark at the foot of the key
      const float mx = (a0.x + a1.x) * 0.5f, my = a1.y - cv.d(4.5f);
      cv.dl->AddCircleFilled(ImVec2(mx, my), cv.d(1.9f), theme::withAlpha(accent, lit > 0.02f ? 1.0f : 0.85f), 12);
    }
    if (note % 12 == 0 && note != kDrumKeysRoot) {
      const std::string oc = ed::noteName(note);
      const float fs = cv.font(7.6f);
      ImGui::PushFont(app().fontMono, fs);
      cv.dl->AddText(ImVec2(a0.x + cv.d(3.0f), a1.y - fs - cv.d(2.0f)), lit > 0.02f ? accent : C.textFaint, oc.c_str());
      ImGui::PopFont();
    }
  }
  for (int i = 0; i + 1 < kDrumKeysWhites; ++i) {
    if (!kBAfter[i % 7]) continue;
    const int note = whiteNote(i) + 1;
    const float bx = kp0.x + static_cast<float>(i + 1) * ww - bw * 0.5f;
    const ImVec2 b0(bx, kp0.y + 0.5f), b1(bx + bw, kp0.y + bh);
    const float lit = litOf(note);
    if (lit > 0.02f) {
      dusk::vgradRect(cv.dl, b0, b1, theme::mix(kBlackTop, accent, 0.55f * lit), theme::mix(kBlackBot, accent, 0.72f * lit), cv.d(2.0f));
      cv.dl->AddRect(b0, b1, accent, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 1.2f);
    } else {
      dusk::vgradRect(cv.dl, b0, b1, note == hoverNote ? theme::mix(kBlackTop, accent, 0.22f) : kBlackTop, kBlackBot, cv.d(2.0f));
      cv.dl->AddRect(b0, b1, C.stageBorder, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 0.8f);
    }
  }
  if (hov && hoverNote >= 0) {
    char hint[96];
    std::snprintf(hint, sizeof hint, "%s, velocity %d%%   (click to hear the drum; higher on the key plays softer)", ed::noteName(hoverNote).c_str(),
                  static_cast<int>(std::lround(vel * 100.0f)));
    a.setHint(hint);
  }
  ImGui::PopID();
}

// The header card: the name on the left, the keyboard, "DRUM SYNTH" before the meter on the right
// (the caller draws its meter in the 760..778 column).
void drumHeader(App& a, const PluginTarget& t, const dusk::Canvas& cv, const char* name, ImU32 accent) {
  const auto& C = cv.c;
  dusk::card(cv, 12, kDrumHeadY, 776, kDrumHeadH);
  ImGui::PushFont(app().fontMonoBold, cv.font(9.5f));
  cv.dl->AddText(ImVec2(cv.p(22, 0).x, theme::textTop(ImGui::GetFont(), cv.font(9.5f), cv.p(0, kDrumHeadY).y, cv.d(kDrumHeadH))), C.textFaint, name);
  ImGui::PopFont();
  drumAuditionKeys(a, t, cv, 96, kDrumHeadY + 6, 592, kDrumHeadH - 12, accent);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const char* fam = "DRUM SYNTH";
  const ImVec2 fs = ui::TextSizeExact(fam);
  cv.dl->AddText(ImVec2(cv.p(752, 0).x - fs.x, theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, kDrumHeadY).y, cv.d(kDrumHeadH))), C.textDim, fam);
  ImGui::PopFont();
}

// (B2: `name` is the row's caption, "AUDITION": the plugin's name is on the plugin header above.)
// The editor body under the header: the same grid moved down by `grow` design units.
dusk::Canvas drumBody(const dusk::Canvas& top, float grow) {
  dusk::Canvas cv = top;
  cv.o.y += top.d(grow);
  cv.h -= grow;
  return cv;
}

// Analytical TPT Zavalishin SVF complex response matching engine/Dsp.h Svf.
struct DrumSvfResp {
  double bpR = 0, bpI = 0, bpMag = 0;
  double hpR = 0, hpI = 0;
};

DrumSvfResp drumSvfComplex(double f, double fc, double res01, double sr) {
  const double g = std::tan(dsp::kPi * std::clamp(fc, 10.0, sr * 0.49) / sr);
  const double k = 2.0 - 1.98 * std::clamp(res01, 0.0, 1.0);
  const double u = std::tan(dsp::kPi * std::clamp(f, 10.0, sr * 0.49) / sr) / std::max(1e-9, g);
  const double dr = 1.0 - u * u;
  const double di = k * u;
  const double dm = std::max(1e-30, dr * dr + di * di);
  DrumSvfResp r;
  r.bpR = (u * di) / dm;
  r.bpI = (u * dr) / dm;
  r.bpMag = std::hypot(r.bpR, r.bpI);
  r.hpR = (-u * u * dr) / dm;
  r.hpI = (u * u * di) / dm;
  return r;
}

double drumOnePoleLpMag(double f, double fc, double sr) {
  if (fc >= 19900.0) return 1.0;
  const double a = std::exp(-dsp::kTwoPi * std::clamp(fc, 1.0, sr * 0.49) / sr);
  const double w = dsp::kTwoPi * f / sr;
  return (1.0 - a) / std::sqrt(std::max(1e-30, 1.0 + a * a - 2.0 * a * std::cos(w)));
}

// The kick's picture: one hit computed with the instrument's own maths (engine/DrumModels.h),
// recomputed when a parameter changes (no velocity, variation or key tracking).
struct KickSimData {
  static constexpr int kSr = 24000;
  static constexpr double kDur = 0.26;
  static constexpr int kN = static_cast<int>(kDur * kSr);
  std::vector<float> params;
  std::vector<float> out;
  std::vector<float> sub;
  std::vector<float> click;
};

drummodel::KickParams kickModel(const PluginState& st) {
  drummodel::KickParams k;
  k.p0 = val(st, KickPitch, 220.0f), k.p1 = val(st, KickEndPitch, 48.0f), k.sweep = val(st, KickSweep, 0.06f);
  k.decay = val(st, KickDecay, 0.45f), k.click = val(st, KickClick, 0.3f), k.drive = val(st, KickDrive, 0.2f);
  k.sub = val(st, KickSub, 0.0f), k.clickTone = val(st, KickClickTone, 4000.0f), k.clickLen = val(st, KickClickLen, 0.004f);
  k.attack = val(st, KickAttack, 0.0f), k.tone = val(st, KickTone, 20000.0f);
  k.noiseLvl = val(st, KickNoise, 0.0f), k.noiseDec = val(st, KickNoiseDecay, 0.08f);
  k.linear = val(st, KickSweepCurve, 0.0f) >= 0.5f;
  return k;
}

const KickSimData& kickSimCache(const PluginTarget& t, const PluginState& st) {
  static std::map<uint64_t, KickSimData> cache;
  KickSimData& d = cache[t.key()];
  if (d.params == st.params && static_cast<int>(d.out.size()) == KickSimData::kN) return d;
  d.params = st.params;
  d.out.resize(static_cast<size_t>(KickSimData::kN));
  d.sub.resize(static_cast<size_t>(KickSimData::kN));
  d.click.resize(static_cast<size_t>(KickSimData::kN));
  const drummodel::KickParams k = kickModel(st);
  constexpr double sr = static_cast<double>(KickSimData::kSr);
  dsp::Noise nz;
  nz.seed(0x4B1C9E21u);
  drummodel::KickState v;
  drummodel::kickStart(v, k, sr);
  for (int i = 0; i < KickSimData::kN; ++i) {
    v.t = static_cast<double>(i) / sr;
    const drummodel::KickParts p = drummodel::kickStep(v, k, 1.0 / sr, k.p0, k.sweep, 1.0, nz.next());
    const size_t idx = static_cast<size_t>(i);
    d.out[idx] = static_cast<float>(p.out);
    d.sub[idx] = static_cast<float>(p.sub);
    d.click[idx] = static_cast<float>(p.click);
  }
  return d;
}

// The snare's picture, the same way: the body and the wires of one hit.
struct SnareSimData {
  static constexpr int kSr = 24000;
  static constexpr double kDur = 0.26;
  static constexpr int kN = static_cast<int>(kDur * kSr);
  std::vector<float> params;
  std::vector<float> body;
  std::vector<float> wire;
};

const SnareSimData& snareSimCache(const PluginTarget& t, const PluginState& st) {
  static std::map<uint64_t, SnareSimData> cache;
  SnareSimData& d = cache[t.key()];
  if (d.params == st.params && static_cast<int>(d.body.size()) == SnareSimData::kN) return d;
  d.params = st.params;
  d.body.resize(static_cast<size_t>(SnareSimData::kN));
  d.wire.resize(static_cast<size_t>(SnareSimData::kN));
  drummodel::SnareParams k;
  k.tone = val(st, SnTone, 0.5f), k.snappy = val(st, SnSnappy, 0.6f), k.body = val(st, SnDecay, 0.12f);
  k.ndec = val(st, SnNoiseDecay, 0.2f), k.tuneHz = val(st, SnTune, 190.0f), k.sweep = val(st, SnSweep, 0.0f);
  k.sweepT = val(st, SnSweepTime, 0.02f), k.band = val(st, SnNoiseBand, 1800.0f), k.width = val(st, SnNoiseWidth, 1.0f);
  k.harm = val(st, SnHarmonics, 0.0f);
  constexpr double sr = static_cast<double>(SnareSimData::kSr);
  dsp::Noise nz;
  nz.seed(0x5A482F19u);
  drummodel::SnareState v;
  drummodel::snareStart(v, k, sr, 1.0);
  for (int i = 0; i < SnareSimData::kN; ++i) {
    v.t = static_cast<double>(i) / sr;
    const drummodel::SnareParts p = drummodel::snareStep(v, k, 1.0 / sr, 1.0, nz.next());
    const size_t idx = static_cast<size_t>(i);
    d.body[idx] = static_cast<float>(p.body);
    d.wire[idx] = static_cast<float>(p.wire);
  }
  return d;
}

// ======================================================================= Kick (gl.kick, Option A — Dual-Scope Pitch & Saturation Lab)
void editorKickFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 534.0f;
  constexpr float kGrow = kDrumHeadH - 32.0f;  // the header is taller than the strip the grid below was laid out under
  const dusk::Canvas top = dusk::begin(width, kW, kH + kGrow);
  const dusk::Canvas cv = drumBody(top, kGrow);
  const auto& C = cv.c;
  const DrumTones T = drumTones(C);

  const double p0 = val(st, KickPitch, 220.0f);
  const double p1 = val(st, KickEndPitch, 48.0f);
  const double sweep = std::max(0.001, static_cast<double>(val(st, KickSweep, 0.06f)));
  const bool linear = val(st, KickSweepCurve, 0.0f) >= 0.5f;
  const double decay = std::max(0.005, static_cast<double>(val(st, KickDecay, 0.45f)));
  const double attack = std::max(0.0, static_cast<double>(val(st, KickAttack, 0.0f)));
  const double subLvl = val(st, KickSub, 0.0f);
  const double clickLvl = val(st, KickClick, 0.3f);
  const double clickTone = val(st, KickClickTone, 4000.0f);
  const double clickLen = std::max(0.0005, static_cast<double>(val(st, KickClickLen, 0.004f)));
  const double noiseLvl = val(st, KickNoise, 0.0f);
  const double noiseDec = std::max(0.001, static_cast<double>(val(st, KickNoiseDecay, 0.08f)));
  const double drive = val(st, KickDrive, 0.2f);
  const double toneHz = val(st, KickTone, 20000.0f);
  const double variation = val(st, KickVariation, 0.0f);

  const KickSimData& sim = kickSimCache(t, st);

  // ---- Header: name, audition keyboard, output meter (the switches live in the Pitch & Body card)
  drumHeader(a, t, top, "AUDITION", T.hot);
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(top, 762, kDrumHeadY + 6, 15, kDrumHeadH - 12, outDb, false, 48.0f);  // output level (the tap is mono)

  // ---- Hero Visualiser Row (y=48..254, h=206)
  // Left Selected Card: Time-Aligned Pitch Sweep Contour over Post-Drive Waveform (x=12, w=466)
  dusk::card(cv, 12, 48, 466, 206, true);
  constexpr double kViewDur = KickSimData::kDur;
  // 1. Pitch Sweep Contour well (x=22, y=58, w=446, h=88)
  {
    const auto sw = dusk::well(cv, 22, 58, 446, 88);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(42.0f), padR = cv.d(10.0f), padT = cv.d(19.0f), padB = cv.d(5.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const double fMin = 20.0;
    const double fMax = std::max(520.0, std::max(p0, p1) * 1.25);
    const double logSpan = std::log(fMax / fMin);
    auto fToY = [&](double f) {
      const double u = std::log(std::clamp(f, fMin, fMax) / fMin) / logSpan;
      return wp0.y + padT + static_cast<float>(1.0 - u) * ph;
    };
    auto tToX = [&](double tm) { return wp0.x + padL + static_cast<float>(tm / kViewDur) * pw; };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    for (double tm : {0.0, 0.05, 0.10, 0.15, 0.20, 0.25}) {
      const float x = tToX(tm);
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    }
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    const double hzTicks[3] = {p1, std::clamp(std::sqrt(p1 * fMax), 90.0, 320.0), fMax > 620.0 ? 800.0 : 400.0};
    for (int ti = 0; ti < 3; ++ti) {
      const double hz = hzTicks[ti];
      const float y = fToY(hz);
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, y), ImVec2(wp0.x + padL + pw, y),
                       ti == 0 ? theme::withAlpha(T.hot, 0.26f) : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[16];
      std::snprintf(lb, sizeof lb, "%.0f Hz", hz);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(5.0f) - ls.x, std::clamp(y - ls.y * 0.5f, wp0.y + padT - cv.d(2.0f), wp1.y - ls.y - 1.0f)),
                     ti == 0 ? T.hot : C.textFaint, lb);
    }
    // Sub octave dashed floor line (End Pitch / 2)
    const double subHz = p1 * 0.5;
    const float ySub = fToY(subHz);
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, ySub), ImVec2(wp0.x + padL + pw, ySub),
                     theme::withAlpha(T.mod, subLvl > 0.01 ? 0.72f : 0.32f), cv.d(3.0f), cv.d(3.0f));
    {
      char subLbl[32];
      std::snprintf(subLbl, sizeof subLbl, "SUB %.0f Hz (%d%%)", subHz, static_cast<int>(std::lround(subLvl * 100.0)));
      const ImVec2 ss = ui::TextSizeExact(subLbl);
      const float sy = std::max(wp0.y + padT + cv.d(1.0f), ySub - ss.y - cv.d(2.0f));
      cv.dl->AddText(ImVec2(wp0.x + padL + pw - ss.x - cv.d(2.0f), sy), theme::withAlpha(T.mod, subLvl > 0.01 ? 0.95f : 0.55f), subLbl);
    }
    ImGui::PopFont();

    // Variation +/- halo polygon + dashed alternate curve + main glowing amber pitch contour
    constexpr int kPN = 96;
    ImVec2 ptsMain[kPN + 1], ptsAlt[kPN + 1], ptsHi[kPN + 1], ptsLo[kPN + 1];
    const auto evalSweep = drummodel::kickPitchAt;
    for (int i = 0; i <= kPN; ++i) {
      const double tm = (static_cast<double>(i) / static_cast<double>(kPN)) * kViewDur;
      const float x = tToX(tm);
      ptsMain[i] = ImVec2(x, fToY(evalSweep(p0, p1, sweep, linear, tm)));
      ptsAlt[i] = ImVec2(x, fToY(evalSweep(p0, p1, sweep, !linear, tm)));
      ptsHi[i] = ImVec2(x, fToY(evalSweep(p0 * (1.0 + 0.1 * variation), p1, sweep * (1.0 + 0.3 * variation), linear, tm)));
      ptsLo[i] = ImVec2(x, fToY(evalSweep(p0 * (1.0 - 0.1 * variation), p1, std::max(0.001, sweep * (1.0 - 0.3 * variation)), linear, tm)));
    }
    if (variation > 0.005) {
      const ImU32 bandCol = theme::withAlpha(T.violet, C.dark ? 0.18f : 0.22f);
      for (int i = 0; i < kPN; ++i) {
        cv.dl->AddQuadFilled(ptsHi[i], ptsHi[i + 1], ptsLo[i + 1], ptsLo[i], bandCol);
      }
    }
    for (int i = 0; i < kPN; i += 2) {
      cv.dl->AddLine(ptsAlt[i], ptsAlt[i + 1], theme::withAlpha(C.textDim, 0.38f), cv.d(1.0f));
    }
    dusk::fillUnder(cv.dl, ptsMain, kPN + 1, wp0.y + padT + ph, T.hot, C.dark ? 0.26f : 0.18f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, ptsMain, kPN + 1, T.hot, cv.d(1.8f), C.dark);
    dusk::glowDot(cv.dl, ImVec2(tToX(0.0) + cv.d(1.5f), fToY(p0)), cv.d(2.8f), T.hot, C.dark);
    if (sweep < kViewDur * 0.96) {
      const double fTau = evalSweep(p0, p1, sweep, linear, sweep);
      dusk::glowDot(cv.dl, ImVec2(tToX(sweep), fToY(fTau)), cv.d(2.6f), T.amberSoft, C.dark);
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(8.0f));
    char hdrL[48];
    const int varPct = static_cast<int>(std::lround(variation * 100.0));
    if (varPct > 0) std::snprintf(hdrL, sizeof hdrL, "PITCH SWEEP CONTOUR (%s \xC2\xB7 VAR \xC2\xB1%d%%)", linear ? "LIN" : "EXP", varPct);
    else std::snprintf(hdrL, sizeof hdrL, "PITCH SWEEP CONTOUR (%s)", linear ? "LIN" : "EXP");
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.0f)), C.textFaint, hdrL);
    char hdrR[48];
    const std::string swStr = drumFmtMs(sweep);
    std::snprintf(hdrR, sizeof hdrR, "%.0f Hz \xE2\x86\x92 %.0f Hz \xC2\xB7 %s", p0, p1, swStr.c_str());
    const ImVec2 rs = ui::TextSizeExact(hdrR);
    cv.dl->AddText(ImVec2(wp1.x - padR - rs.x, wp0.y + cv.d(4.0f)), T.hot, hdrR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##kick_pitch_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Pitch sweep trajectory from Start Pitch to End Pitch (violet band = Variation; cyan line = Sub octave)");
  }

  // 2. Post-Drive Waveform well (x=22, y=152, w=446, h=92)
  {
    const auto sw = dusk::well(cv, 22, 152, 446, 92);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(42.0f), padR = cv.d(10.0f), padT = cv.d(20.0f), padB = cv.d(15.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const float cy = wp0.y + padT + ph * 0.50f;
    const float ampH = ph * 0.38f;
    auto tToX = [&](double tm) { return wp0.x + padL + static_cast<float>(tm / kViewDur) * pw; };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    for (double tm : {0.0, 0.05, 0.10, 0.15, 0.20, 0.25}) {
      const float x = tToX(tm);
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[16];
      std::snprintf(lb, sizeof lb, "%.0f ms", tm * 1000.0);
      const ImVec2 ls = ui::TextSizeExact(lb);
      float lx = x - ls.x * 0.5f;
      if (tm <= 0.001) lx = x;
      else if (tm >= 0.249) lx = x - ls.x;
      cv.dl->AddText(ImVec2(lx, wp1.y - cv.d(12.5f)), C.textFaint, lb);
    }
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, cy), ImVec2(wp0.x + padL + pw, cy), C.gridLine, cv.d(2.5f), cv.d(3.0f));
    {
      const ImVec2 s1 = ui::TextSizeExact("+1"), s0 = ui::TextSizeExact("0"), sm = ui::TextSizeExact("-1");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - s1.x, wp0.y + padT), C.textFaint, "+1");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - s0.x, cy - s0.y * 0.5f), C.textFaint, "0");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - sm.x, wp0.y + padT + ph - sm.y), C.textFaint, "-1");
    }
    ImGui::PopFont();

    // Click transient zone (0..clickLen)
    if (clickLvl > 0.005) {
      const float clkW = std::max(cv.d(3.5f), static_cast<float>(clickLen / kViewDur) * pw);
      cv.dl->AddRectFilled(ImVec2(wp0.x + padL, wp0.y + padT), ImVec2(wp0.x + padL + clkW, wp0.y + padT + ph),
                           theme::withAlpha(T.rose, C.dark ? 0.20f : 0.16f));
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL + clkW, wp0.y + padT), ImVec2(wp0.x + padL + clkW, wp0.y + padT + ph),
                       theme::withAlpha(T.rose, 0.72f), cv.d(2.0f), cv.d(2.0f));
    }

    // Sub-octave cyan overlay
    if (subLvl > 0.005) {
      constexpr int kSubM = 220;
      ImVec2 subPts[kSubM + 1];
      for (int i = 0; i <= kSubM; ++i) {
        const size_t idx = std::min(sim.sub.size() - 1, static_cast<size_t>((static_cast<double>(i) / kSubM) * (sim.sub.size() - 1)));
        const float x = wp0.x + padL + (static_cast<float>(i) / kSubM) * pw;
        subPts[i] = ImVec2(x, cy - std::clamp(sim.sub[idx] * 1.15f, -1.0f, 1.0f) * ampH);
      }
      cv.dl->AddPolyline(subPts, kSubM + 1, theme::withAlpha(T.mod, 0.56f), 0, cv.d(1.05f));
    }

    // Post-drive kick waveform
    constexpr int kWaveM = 360;
    ImVec2 wavePts[kWaveM + 1];
    for (int i = 0; i <= kWaveM; ++i) {
      const size_t idx = std::min(sim.out.size() - 1, static_cast<size_t>((static_cast<double>(i) / kWaveM) * (sim.out.size() - 1)));
      const float x = wp0.x + padL + (static_cast<float>(i) / kWaveM) * pw;
      wavePts[i] = ImVec2(x, cy - std::clamp(sim.out[idx], -1.0f, 1.0f) * ampH);
    }
    dusk::glowPoly(cv.dl, wavePts, kWaveM + 1, T.hot, cv.d(1.4f), C.dark);

    // Dashed +/- amplitude decay envelope (lime)
    constexpr int kEnvM = 72;
    ImVec2 envTop[kEnvM + 1], envBot[kEnvM + 1];
    for (int i = 0; i <= kEnvM; ++i) {
      const double tm = (static_cast<double>(i) / kEnvM) * kViewDur;
      const double amp = drummodel::kickAmpAt(decay, attack, tm);
      const float x = tToX(tm);
      envTop[i] = ImVec2(x, cy - static_cast<float>(amp) * ampH);
      envBot[i] = ImVec2(x, cy + static_cast<float>(amp) * ampH);
    }
    for (int i = 0; i < kEnvM; i += 2) {
      cv.dl->AddLine(envTop[i], envTop[i + 1], theme::withAlpha(T.led, 0.78f), cv.d(1.05f));
      cv.dl->AddLine(envBot[i], envBot[i + 1], theme::withAlpha(T.led, 0.44f), cv.d(1.0f));
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(7.9f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.0f)), C.textFaint,
                   "POST-DRIVE WAVEFORM \xC2\xB7 SUB (CYAN) \xC2\xB7 CLICK (ROSE)");
    char hdrR[48];
    const std::string decS = drumFmtMs(decay), clkS = drumFmtMs(clickLen);
    std::snprintf(hdrR, sizeof hdrR, "DEC %s \xC2\xB7 CLK %s", decS.c_str(), clkS.c_str());
    const ImVec2 rs = ui::TextSizeExact(hdrR);
    cv.dl->AddText(ImVec2(wp1.x - padR - rs.x, wp0.y + cv.d(4.0f)), T.led, hdrR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##kick_wave_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Simulated post-drive Kick waveform aligned with Pitch Sweep (cyan = Sub, rose = Click zone, lime = Decay)");
  }

  // Right Hero Card: tanh Drive + Tone LP/Click Bode + Layer Envelopes (x=486, w=302)
  dusk::card(cv, 486, 48, 302, 206);
  // 3. tanh Drive transfer curve (x=496, y=58, w=136, h=92)
  {
    const auto sw = dusk::well(cv, 496, 58, 136, 92);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(10.0f), padR = cv.d(10.0f), padT = cv.d(18.0f), padB = cv.d(14.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const float cx = wp0.x + padL + pw * 0.5f, cy = wp0.y + padT + ph * 0.5f;

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, cy), ImVec2(wp0.x + padL + pw, cy), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(cx, wp0.y + padT), ImVec2(cx, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, wp0.y + padT + ph), ImVec2(wp0.x + padL + pw, wp0.y + padT),
                     theme::withAlpha(C.textFaint, 0.55f), cv.d(2.5f), cv.d(2.5f));
    constexpr int kDN = 48;
    ImVec2 pts[kDN + 1];
    for (int i = 0; i <= kDN; ++i) {
      const double u = static_cast<double>(i) / kDN;
      const double x = -1.0 + 2.0 * u;
      const double y = drummodel::kickShape(x, drive);
      pts[i] = ImVec2(wp0.x + padL + static_cast<float>(u) * pw, cy - static_cast<float>(y) * (ph * 0.46f));
    }
    dusk::glowPoly(cv.dl, pts, kDN + 1, T.rose, cv.d(1.65f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(4.0f)), C.textFaint, "DRIVE CURVE");
    char pct[16];
    std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(std::lround(drive * 100.0)));
    const ImVec2 ps = ui::TextSizeExact(pct);
    cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ps.x, wp0.y + cv.d(4.0f)), T.rose, pct);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.4f));
    char sat[24];
    std::snprintf(sat, sizeof sat, "%.2f\xC3\x97 SAT", drummodel::kickDriveGain(drive));
    const ImVec2 ss = ui::TextSizeExact(sat);
    cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ss.x, wp1.y - cv.d(11.5f)), C.textDim, sat);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##kick_drv_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Drive: how the body is rounded off as it gets louder (output against input)");
  }

  // 4. Tone LP + Click BP Bode (x=640, y=58, w=138, h=92)
  {
    const auto sw = dusk::well(cv, 640, 58, 138, 92);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(14.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 150.0, kFMax = 20000.0;
    const double logSpan = std::log(kFMax / kFMin);
    auto fToX = [&](double f) {
      return wp0.x + padL + static_cast<float>(std::log(std::clamp(f, kFMin, kFMax) / kFMin) / logSpan) * pw;
    };
    auto dbToY = [&](double db) {
      return wp0.y + padT + static_cast<float>(1.0 - (std::clamp(db, -24.0, 6.0) + 24.0) / 30.0) * ph;
    };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(7.3f));
    for (double f : {500.0, 2000.0, 8000.0}) {
      const float x = fToX(f);
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(x - ls.x * 0.5f, wp1.y - cv.d(11.5f)), C.textFaint, lb);
    }
    ImGui::PopFont();
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, dbToY(0.0)), ImVec2(wp0.x + padL + pw, dbToY(0.0)), C.gridLine, cv.d(2.0f), cv.d(3.0f));

    constexpr int kFN = 56;
    ImVec2 clkPts[kFN + 1], lpPts[kFN + 1];
    for (int i = 0; i <= kFN; ++i) {
      const double u = static_cast<double>(i) / kFN;
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const float x = wp0.x + padL + static_cast<float>(u) * pw;
      const double mClk = drumSvfComplex(f, clickTone, 0.1, 48000.0).bpMag * std::max(0.08, clickLvl) * 1.4;
      clkPts[i] = ImVec2(x, dbToY(20.0 * std::log10(std::max(1e-3, mClk))));
      const double mLp = drumOnePoleLpMag(f, toneHz, 48000.0);
      lpPts[i] = ImVec2(x, dbToY(20.0 * std::log10(std::max(1e-3, mLp))));
    }
    if (clickLvl > 0.005) {
      for (int i = 0; i < kFN; i += 2) {
        cv.dl->AddLine(clkPts[i], clkPts[i + 1], theme::withAlpha(T.rose, 0.85f), cv.d(1.2f));
      }
    }
    dusk::fillUnder(cv.dl, lpPts, kFN + 1, wp0.y + padT + ph, T.mod, C.dark ? 0.24f : 0.16f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, lpPts, kFN + 1, T.mod, cv.d(1.55f), C.dark);
    const double toneDotDb = toneHz >= 19900.0 ? 0.0 : 20.0 * std::log10(std::max(1e-3, drumOnePoleLpMag(toneHz, toneHz, 48000.0)));
    dusk::glowDot(cv.dl, ImVec2(fToX(toneHz), dbToY(toneDotDb)), cv.d(2.5f), T.mod, C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(7.7f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(6.0f), wp0.y + cv.d(4.0f)), C.textFaint, "TONE LP \xC2\xB7 CLK");
    const std::string tStr = drumFmtHz(toneHz);
    const ImVec2 ts = ui::TextSizeExact(tStr.c_str());
    cv.dl->AddText(ImVec2(wp1.x - cv.d(6.0f) - ts.x, wp0.y + cv.d(4.0f)), T.mod, tStr.c_str());
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##kick_tone_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Post-drive 1-pole Tone lowpass (cyan) and Click transient bandpass (rose)");
  }

  // 5. Layer Envelopes (x=496, y=156, w=282, h=88)
  {
    const auto sw = dusk::well(cv, 496, 156, 282, 88);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(14.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(14.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kEDur = 0.24;

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(7.3f));
    for (double tm : {0.0, 0.06, 0.12, 0.18, 0.24}) {
      const float x = wp0.x + padL + static_cast<float>(tm / kEDur) * pw;
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[14];
      std::snprintf(lb, sizeof lb, "%.0f ms", tm * 1000.0);
      const ImVec2 ls = ui::TextSizeExact(lb);
      float lx = x - ls.x * 0.5f;
      if (tm <= 0.001) lx = x;
      else if (tm >= kEDur - 0.001) lx = x - ls.x;
      cv.dl->AddText(ImVec2(lx, wp1.y - cv.d(11.5f)), C.textFaint, lb);
    }
    ImGui::PopFont();
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, wp0.y + padT + ph * 0.5f), ImVec2(wp0.x + padL + pw, wp0.y + padT + ph * 0.5f), C.gridSub,
                     cv.d(2.0f), cv.d(3.0f));

    constexpr int kEN = 80;
    ImVec2 bPts[kEN + 1], nPts[kEN + 1];
    ImVec2 cPts[32];
    int cCnt = 0;
    for (int i = 0; i <= kEN; ++i) {
      const double u = static_cast<double>(i) / kEN;
      const double tm = u * kEDur;
      const float x = wp0.x + padL + static_cast<float>(u) * pw;
      const double ab = drummodel::kickAmpAt(decay, attack, tm);
      const double an = std::min(1.0, noiseLvl * 2.2 * drummodel::kickNoiseAt(noiseDec, tm));
      bPts[i] = ImVec2(x, wp0.y + padT + static_cast<float>(1.0 - ab) * ph);
      nPts[i] = ImVec2(x, wp0.y + padT + static_cast<float>(1.0 - an) * ph);
    }
    if (clickLvl > 0.005) {
      cPts[cCnt++] = ImVec2(wp0.x + padL, wp0.y + padT + static_cast<float>(1.0 - std::clamp(clickLvl, 0.0, 1.0)) * ph);
      cPts[cCnt++] = ImVec2(wp0.x + padL + static_cast<float>(std::min(1.0, clickLen / kEDur)) * pw, wp0.y + padT + ph);
    }
    dusk::fillUnder(cv.dl, bPts, kEN + 1, wp0.y + padT + ph, T.led, C.dark ? 0.24f : 0.16f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, bPts, kEN + 1, T.led, cv.d(1.5f), C.dark);
    if (noiseLvl > 0.005) {
      for (int i = 0; i < kEN; i += 2) {
        cv.dl->AddLine(nPts[i], nPts[i + 1], theme::withAlpha(T.violet, 0.90f), cv.d(1.35f));
      }
    }
    if (cCnt >= 2) dusk::glowPoly(cv.dl, cPts, cCnt, T.rose, cv.d(1.65f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(4.0f)), C.textFaint, "LAYER ENVELOPES");
    const char* leg = "BODY \xC2\xB7 NOISE \xC2\xB7 CLK";
    const ImVec2 ls = ui::TextSizeExact(leg);
    cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ls.x, wp0.y + cv.d(4.0f)), T.led, leg);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##kick_env_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Body decay (lime), Noise decay (violet dashed), and Click transient (rose) envelopes");
  }

  // ---- Bottom Row: 3 Balanced Dusk Grid Synthesis Cards (y=262..526, h=264)
  // Card 1: PITCH & BODY (x=12, w=274) — 8 params
  dusk::card(cv, 12, 262, 274, 264);
  dusk::cardStripe(cv, 12, 262, 274, T.hot);
  {
    char rBuf[32];
    std::snprintf(rBuf, sizeof rBuf, "%.0f \xE2\x86\x92 %.0f Hz", p0, p1);
    dusk::caption(cv, 24, 272, 250, "PITCH & BODY", rBuf, T.hot);
  }
  dusk::tintKnob(a, t, cv, KickPitch, 64, 294, 36, "Start Pitch", 82, T.hot, true, drumFmtHz);
  dusk::tintKnob(a, t, cv, KickEndPitch, 149, 294, 36, "End Pitch", 82, T.hot, true, drumFmtHz);
  dusk::tintKnob(a, t, cv, KickSweep, 234, 294, 36, "Sweep", 82, T.amberSoft, false, drumFmtMs);
  dusk::tintKnob(a, t, cv, KickDecay, 64, 374, 32, "Decay", 82, T.led, false, drumFmtMs);
  dusk::tintKnob(a, t, cv, KickAttack, 149, 374, 32, "Attack", 82, T.amberSoft, false, drumFmtMs);
  dusk::tintKnob(a, t, cv, KickSub, 234, 374, 32, "Sub", 82, T.mod, false, drumFmtPct);
  dusk::rule(cv, 24, 448, 250);
  static const char* kCurveCard[2] = {"Exp Curve", "Lin Curve"};
  dusk::tintSeg(a, t, cv, KickSweepCurve, 24, 458, 146, 22, kCurveCard, 2, T.hot, 9.2f, dusk::TintOpts().tag("kick_c1_curve"));
  dusk::tintToggle(a, t, cv, KickKeyTrack, 176, 458, 98, 22, "Key Track", T.hot, 9.5f, dusk::TintOpts().led(T.led).tag("kick_c1_kt"));
  {
    char subVal[32];
    std::snprintf(subVal, sizeof subVal, "%.1f Hz \xC2\xB7 %d%%", p1 * 0.5, static_cast<int>(std::lround(subLvl * 100.0)));
    dusk::readout(cv, 24, 488, 250, 24, "Sub Octave Floor", subVal, static_cast<float>(subLvl), T.mod, false);
  }

  // Card 2: CLICK & NOISE (x=294, w=248) — 5 params + 0–16 ms Transient Zoom
  dusk::card(cv, 294, 262, 248, 264);
  dusk::cardStripe(cv, 294, 262, 248, T.rose);
  {
    char rBuf[32];
    const std::string ctS = drumFmtHz(clickTone), clS = drumFmtMs(clickLen);
    std::snprintf(rBuf, sizeof rBuf, "%s \xC2\xB7 %s", ctS.c_str(), clS.c_str());
    dusk::caption(cv, 306, 272, 224, "CLICK & NOISE", rBuf, T.rose);
  }
  dusk::tintKnob(a, t, cv, KickClick, 342, 294, 34, "Click", 74, T.rose, true, drumFmtPct);
  dusk::tintKnob(a, t, cv, KickClickTone, 418, 294, 34, "Click Tone", 74, T.rose, false, drumFmtHz);
  dusk::tintKnob(a, t, cv, KickClickLen, 494, 294, 34, "Click Len", 74, T.rose, false, drumFmtMs);
  dusk::tintKnob(a, t, cv, KickNoise, 368, 374, 32, "Noise", 88, T.violet, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, KickNoiseDecay, 468, 374, 32, "Noise Dec", 88, T.violet, false, drumFmtMs);
  // 0–16 ms Transient Zoom mini scope (x=306, y=452, w=224, h=60)
  {
    const auto sw = dusk::well(cv, 306, 452, 224, 60);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f), padT = cv.d(19.0f), padB = cv.d(6.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(10.0f, hh - padT - padB);
    const float cy = wp0.y + padT + ph * 0.56f;
    constexpr double kZoomDur = 0.016;

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, cy), ImVec2(wp0.x + padL + pw, cy), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    constexpr int kZN = 76;
    ImVec2 clkPts[kZN + 1], attPts[kZN + 1];
    for (int i = 0; i <= kZN; ++i) {
      const double u = static_cast<double>(i) / kZN;
      const double tm = u * kZoomDur;
      const float x = wp0.x + padL + static_cast<float>(u) * pw;
      const size_t idx = std::min(sim.click.size() - 1, static_cast<size_t>(tm * KickSimData::kSr));
      const float cl = std::clamp(sim.click[idx] * 1.15f, -0.85f, 0.85f);
      clkPts[i] = ImVec2(x, cy - cl * ph * 0.44f);
      const double aa = (attack > 0.0 && tm < attack) ? (tm / attack) : 1.0;
      attPts[i] = ImVec2(x, wp0.y + padT + cv.d(2.0f) + static_cast<float>(1.0 - aa) * (ph - cv.d(4.0f)));
    }
    for (int i = 0; i < kZN; i += 2) {
      cv.dl->AddLine(attPts[i], attPts[i + 1], theme::withAlpha(T.hot, 0.68f), cv.d(1.05f));
    }
    dusk::glowPoly(cv.dl, clkPts, kZN + 1, T.rose, cv.d(1.35f), C.dark);

    ImGui::PushFont(app().fontMonoBold, cv.font(7.4f));
    cv.dl->AddText(ImVec2(wp0.x + cv.d(7.0f), wp0.y + cv.d(4.0f)), C.textFaint, "0\xE2\x80\x93" "16 ms TRANSIENT");
    char trR[36];
    const std::string aS = drumFmtMs(attack), cS = drumFmtMs(clickLen);
    std::snprintf(trR, sizeof trR, "ATK %s \xC2\xB7 CLK %s", aS.c_str(), cS.c_str());
    const ImVec2 ts = ui::TextSizeExact(trR);
    cv.dl->AddText(ImVec2(wp1.x - cv.d(7.0f) - ts.x, wp0.y + cv.d(4.0f)), T.rose, trR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##kick_zoom_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("0 to 16 ms transient zoom: Click burst (rose) and Body attack ramp (amber dashed)");
  }

  // Card 3: DRIVE & OUTPUT (x=550, w=238) — 4 params
  dusk::card(cv, 550, 262, 238, 264);
  dusk::cardStripe(cv, 550, 262, 238, T.led);
  {
    char rBuf[32];
    const std::string tS = drumFmtHz(toneHz);
    std::snprintf(rBuf, sizeof rBuf, "TONE %s", tS.c_str());
    dusk::caption(cv, 562, 272, 214, "DRIVE & OUTPUT", rBuf, T.led);
  }
  dusk::tintKnob(a, t, cv, KickDrive, 614, 294, 36, "Drive", 86, T.rose, true, drumFmtPct);
  dusk::tintKnob(a, t, cv, KickTone, 724, 294, 36, "Tone", 86, T.mod, false, drumFmtHz);
  dusk::tintKnob(a, t, cv, KickVariation, 614, 374, 32, "Variation", 86, T.violet, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, KickVolume, 724, 372, 36, "Volume", 86, T.led, true, drumFmtPct);
  dusk::rule(cv, 562, 448, 214);
  {
    char satVal[28];
    std::snprintf(satVal, sizeof satVal, "%.2f\xC3\x97 gain", 1.0 + drive * 8.0);
    dusk::readout(cv, 562, 458, 214, 24, "Drive Gain", satVal, static_cast<float>(drive), T.rose, false);
    char varVal[28];
    const int vp = static_cast<int>(std::lround(variation * 100.0));
    if (vp > 0) std::snprintf(varVal, sizeof varVal, "\xC2\xB1%d%% Organic", vp);
    else std::snprintf(varVal, sizeof varVal, "0%% Locked");
    dusk::readout(cv, 562, 488, 214, 24, "Pitch Variation", varVal, static_cast<float>(variation), T.violet, false);
  }

  dusk::end(top);
}

// ======================================================================= Snare (gl.snare, Option A — Body/Wire Envelope & Bandpass Lab)
void editorSnareFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kW = 800.0f, kH = 534.0f;
  constexpr float kGrow = kDrumHeadH - 32.0f;  // the header is taller than the strip the grid below was laid out under
  const dusk::Canvas top = dusk::begin(width, kW, kH + kGrow);
  const dusk::Canvas cv = drumBody(top, kGrow);
  const auto& C = cv.c;
  const DrumTones T = drumTones(C);

  const double tune = val(st, SnTune, 190.0f);
  const double tone = val(st, SnTone, 0.5f);
  const double bodyDec = std::max(0.005, static_cast<double>(val(st, SnDecay, 0.12f)));
  const double harm = val(st, SnHarmonics, 0.0f);
  const double sweep = val(st, SnSweep, 0.0f);
  const double sweepT = std::max(0.001, static_cast<double>(val(st, SnSweepTime, 0.02f)));
  const double snappy = val(st, SnSnappy, 0.6f);
  const double noiseDec = std::max(0.005, static_cast<double>(val(st, SnNoiseDecay, 0.2f)));
  const double noiseBand = val(st, SnNoiseBand, 1800.0f);
  const double noiseWidth = val(st, SnNoiseWidth, 1.0f);
  const double ring = val(st, SnRing, 0.0f);
  const double click = val(st, SnClick, 0.0f);
  const double tilt = val(st, SnTilt, 0.0f);
  const double velTone = val(st, SnVelTone, 0.0f);
  const double mode2Hz = tune * drummodel::kSnareMode2;

  const SnareSimData& sim = snareSimCache(t, st);

  // ---- Header: name, audition keyboard, output meter (the shell and wire values read out in the cards)
  drumHeader(a, t, top, "AUDITION", T.hot);
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(top, 762, kDrumHeadY + 6, 15, kDrumHeadH - 12, outDb, false, 48.0f);  // output level (the tap is mono)

  // ---- Hero Visualiser Row (y=48..254, h=206)
  // Left Selected Card: Dual Body-Shell (amber) + Snare-Wire (cyan) Envelope Waveform Overlay (x=12, w=446)
  dusk::card(cv, 12, 48, 446, 206, true);
  {
    const auto sw = dusk::well(cv, 22, 58, 426, 186);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(32.0f), padR = cv.d(10.0f), padT = cv.d(20.0f), padB = cv.d(15.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kDur = SnareSimData::kDur;
    const float cy = wp0.y + padT + ph * 0.52f;
    const float ampH = ph * 0.44f;
    auto tToX = [&](double tm) { return wp0.x + padL + static_cast<float>(tm / kDur) * pw; };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(7.5f));
    for (double tm : {0.0, 0.05, 0.10, 0.15, 0.20, 0.25}) {
      const float x = tToX(tm);
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[14];
      std::snprintf(lb, sizeof lb, "%.0f ms", tm * 1000.0);
      const ImVec2 ls = ui::TextSizeExact(lb);
      float lx = x - ls.x * 0.5f;
      if (tm <= 0.001) lx = x;
      else if (tm >= 0.249) lx = x - ls.x;
      cv.dl->AddText(ImVec2(lx, wp1.y - cv.d(12.5f)), C.textFaint, lb);
    }
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, cy), ImVec2(wp0.x + padL + pw, cy), C.gridLine, cv.d(2.5f), cv.d(3.0f));
    {
      const ImVec2 s100 = ui::TextSizeExact("100"), s0 = ui::TextSizeExact("0");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(5.0f) - s100.x, wp0.y + padT), C.textFaint, "100");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(5.0f) - s0.x, cy - s0.y * 0.5f), C.textFaint, "0");
    }
    ImGui::PopFont();

    // Stick click highlight band at t = 0..1.5 ms
    if (click > 0.005) {
      const float clkW = std::max(cv.d(3.5f), tToX(0.004) - (wp0.x + padL));
      cv.dl->AddRectFilled(ImVec2(wp0.x + padL, wp0.y + padT), ImVec2(wp0.x + padL + clkW, wp0.y + padT + ph),
                           theme::withAlpha(T.rose, C.dark ? 0.24f : 0.18f));
    }

    // Symmetrical Wire & Body simulated waveforms
    constexpr int kWM = 320;
    ImVec2 wPts[kWM + 1], bPts[kWM + 1];
    for (int i = 0; i <= kWM; ++i) {
      const size_t idx = std::min(sim.body.size() - 1, static_cast<size_t>((static_cast<double>(i) / kWM) * (sim.body.size() - 1)));
      const float x = wp0.x + padL + (static_cast<float>(i) / kWM) * pw;
      wPts[i] = ImVec2(x, cy - std::clamp(sim.wire[idx] * 1.45f, -1.0f, 1.0f) * ampH);
      bPts[i] = ImVec2(x, cy - std::clamp(sim.body[idx] * 1.75f, -1.0f, 1.0f) * ampH);
    }
    if (snappy > 0.005) cv.dl->AddPolyline(wPts, kWM + 1, theme::withAlpha(T.mod, 0.45f), 0, cv.d(0.95f));
    cv.dl->AddPolyline(bPts, kWM + 1, theme::withAlpha(T.hot, 0.65f), 0, cv.d(1.1f));

    // Dual upper envelopes + mirrored lower dashed envelopes
    constexpr int kEM = 88;
    ImVec2 envBody[kEM + 1], envWire[kEM + 1], envBodyLo[kEM + 1], envWireLo[kEM + 1];
    for (int i = 0; i <= kEM; ++i) {
      const double tm = (static_cast<double>(i) / kEM) * kDur;
      const float x = tToX(tm);
      const float dyB = static_cast<float>(drummodel::snareBodyEnv(bodyDec, tm)) * ampH * 0.96f;
      const float dyW = static_cast<float>(drummodel::snareWireEnv(noiseDec, tm) * snappy) * ampH * 1.02f;
      envBody[i] = ImVec2(x, cy - dyB);
      envWire[i] = ImVec2(x, cy - dyW);
      envBodyLo[i] = ImVec2(x, cy + dyB);
      envWireLo[i] = ImVec2(x, cy + dyW);
    }
    for (int i = 0; i < kEM; i += 2) {
      if (snappy > 0.005) cv.dl->AddLine(envWireLo[i], envWireLo[i + 1], theme::withAlpha(T.mod, 0.36f), cv.d(1.0f));
      cv.dl->AddLine(envBodyLo[i], envBodyLo[i + 1], theme::withAlpha(T.hot, 0.38f), cv.d(1.0f));
    }
    if (snappy > 0.005) {
      dusk::fillUnder(cv.dl, envWire, kEM + 1, cy, T.mod, C.dark ? 0.22f : 0.14f, 0.0f, wp0.y + padT);
      dusk::glowPoly(cv.dl, envWire, kEM + 1, T.mod, cv.d(1.75f), C.dark);
    }
    dusk::fillUnder(cv.dl, envBody, kEM + 1, cy, T.hot, C.dark ? 0.24f : 0.16f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, envBody, kEM + 1, T.hot, cv.d(1.85f), C.dark);

    // Pitch sweep dot at t = sweepTime
    if (sweep > 0.05 && sweepT < kDur * 0.95) {
      const float xSw = tToX(sweepT);
      const float ySw = cy - static_cast<float>(drummodel::snareBodyEnv(bodyDec, sweepT)) * ampH * 0.96f;
      dusk::glowDot(cv.dl, ImVec2(xSw, ySw), cv.d(2.8f), T.hot, C.dark);
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(7.9f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.0f)), C.textFaint,
                   "BODY SHELL (AMBER) \xC2\xB7 SNARE WIRES (CYAN)");
    char hdrR[36];
    const std::string bS = drumFmtMs(bodyDec), nS = drumFmtMs(noiseDec);
    std::snprintf(hdrR, sizeof hdrR, "%s / %s", bS.c_str(), nS.c_str());
    const ImVec2 rs = ui::TextSizeExact(hdrR);
    cv.dl->AddText(ImVec2(wp1.x - padR - rs.x, wp0.y + cv.d(4.0f)), T.mod, hdrR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##snare_env_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Dual Body Shell (amber) and Snare Wire (cyan) envelopes overlaid on composite waveform");
  }

  // Right Hero Card: Wire Filter · Tilt · Shell Modes Bode (x=466, w=322)
  dusk::card(cv, 466, 48, 322, 206);
  {
    const auto sw = dusk::well(cv, 476, 58, 302, 186);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(26.0f), padR = cv.d(8.0f), padT = cv.d(18.0f), padB = cv.d(15.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 80.0, kFMax = 18000.0;
    const double logSpan = std::log(kFMax / kFMin);
    auto fToX = [&](double f) {
      return wp0.x + padL + static_cast<float>(std::log(std::clamp(f, kFMin, kFMax) / kFMin) / logSpan) * pw;
    };
    auto dbToY = [&](double db) {
      return wp0.y + padT + static_cast<float>(1.0 - (std::clamp(db, -24.0, 12.0) + 24.0) / 36.0) * ph;
    };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMono, cv.font(7.4f));
    for (double f : {100.0, 300.0, 1000.0, 3000.0, 10000.0}) {
      const float x = fToX(f);
      dusk::dashedLine(cv.dl, ImVec2(x, wp0.y + padT), ImVec2(x, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char lb[12];
      if (f >= 1000.0) std::snprintf(lb, sizeof lb, "%.0fk", f / 1000.0);
      else std::snprintf(lb, sizeof lb, "%.0f", f);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(x - ls.x * 0.5f, wp1.y - cv.d(12.5f)), C.textFaint, lb);
    }
    for (int db : {6, 0, -12, -24}) {
      const float y = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, y), ImVec2(wp0.x + padL + pw, y), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f),
                       cv.d(3.0f));
      char lb[12];
      if (db > 0) std::snprintf(lb, sizeof lb, "+%d", db);
      else std::snprintf(lb, sizeof lb, "%d", db);
      const ImVec2 ls = ui::TextSizeExact(lb);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(4.0f) - ls.x, std::clamp(y - ls.y * 0.5f, wp0.y + padT - cv.d(1.0f), wp1.y - ls.y)),
                     C.textFaint, lb);
    }
    ImGui::PopFont();

    // Glowing dual shell modal stems (f0, 1.47*f0) + harmonic shaper overtones (2*f0, 2.94*f0)
    const double hAbs = std::fabs(harm);
    const double m1Db = 8.5 - tone * 3.0;
    const double m2Db = -10.0 + tone * 16.5;
    const double m3Db = -18.0 + hAbs * 16.0;
    const double m4Db = -21.0 + hAbs * 14.0;
    struct ModeStem {
      double hz;
      double db;
      ImU32 col;
      bool show;
    };
    const ModeStem modes[4] = {
        {tune, m1Db, T.hot, true},
        {mode2Hz, m2Db, T.amberSoft, tone > 0.02},
        {tune * 2.0, m3Db, T.violet, hAbs > 0.02},
        {tune * 2.0 * drummodel::kSnareMode2, m4Db, T.violet, hAbs > 0.02},
    };
    const float yBot = wp0.y + padT + ph;
    for (const ModeStem& m : modes) {
      if (!m.show) continue;
      const float mx = fToX(m.hz);
      const float my = dbToY(m.db);
      cv.dl->AddLine(ImVec2(mx, yBot), ImVec2(mx, my), theme::withAlpha(m.col, 0.85f), cv.d(2.3f));
      dusk::glowDot(cv.dl, ImVec2(mx, my), cv.d(2.3f), m.col, C.dark);
    }

    // Exact SVF (HP*width + BP*(1-width)*1.5) * 1.2 * RBJ HighShelf(1 kHz, Q 0.6, tiltDb)
    const double res = drummodel::snareWireDamp(noiseWidth);
    constexpr int kBN = 96;
    auto evalWireCurve = [&](double velDelta, ImVec2* dst) {
      const double vt = drummodel::snareVelToneFactor(velTone, 0.75 + velDelta);
      const double tiltDb = drummodel::snareTiltDb(tilt, velTone, 0.75 + velDelta);
      dsp::Biquad shelf;
      shelf.set(dsp::Biquad::HighShelf, 48000.0, 1000.0, 0.6, tiltDb);
      const double fc = noiseBand * vt;
      for (int i = 0; i <= kBN; ++i) {
        const double u = static_cast<double>(i) / kBN;
        const double f = kFMin * std::pow(kFMax / kFMin, u);
        const DrumSvfResp sv = drumSvfComplex(f, fc, res, 48000.0);
        const double wR = noiseWidth >= 0.999 ? sv.hpR : noiseWidth * sv.hpR + (1.0 - noiseWidth) * drummodel::kSnareBandMix * sv.bpR;
        const double wI = noiseWidth >= 0.999 ? sv.hpI : noiseWidth * sv.hpI + (1.0 - noiseWidth) * drummodel::kSnareBandMix * sv.bpI;
        const double mag = std::hypot(wR, wI) * drummodel::kSnareWireGain * shelf.magnitude(f, 48000.0);
        dst[i] = ImVec2(wp0.x + padL + static_cast<float>(u) * pw, dbToY(20.0 * std::log10(std::max(1e-3, mag))));
      }
    };

    ImVec2 ptsNom[kBN + 1];
    evalWireCurve(0.0, ptsNom);
    if (std::fabs(velTone) > 0.01) {
      ImVec2 ptsSoft[kBN + 1], ptsHard[kBN + 1];
      evalWireCurve(-0.45, ptsSoft);
      evalWireCurve(+0.25, ptsHard);
      for (int i = 0; i < kBN; i += 2) {
        cv.dl->AddLine(ptsSoft[i], ptsSoft[i + 1], theme::withAlpha(T.violet, 0.58f), cv.d(1.0f));
        cv.dl->AddLine(ptsHard[i], ptsHard[i + 1], theme::withAlpha(T.rose, 0.68f), cv.d(1.0f));
      }
    }
    dusk::fillUnder(cv.dl, ptsNom, kBN + 1, yBot, T.mod, C.dark ? 0.26f : 0.16f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, ptsNom, kBN + 1, T.mod, cv.d(1.75f), C.dark);
    {
      dsp::Biquad shelf;
      shelf.set(dsp::Biquad::HighShelf, 48000.0, 1000.0, 0.6, tilt);
      const DrumSvfResp sv = drumSvfComplex(noiseBand, noiseBand, res, 48000.0);
      const double wR = noiseWidth >= 0.999 ? sv.hpR : noiseWidth * sv.hpR + (1.0 - noiseWidth) * drummodel::kSnareBandMix * sv.bpR;
      const double wI = noiseWidth >= 0.999 ? sv.hpI : noiseWidth * sv.hpI + (1.0 - noiseWidth) * drummodel::kSnareBandMix * sv.bpI;
      const double mC = std::hypot(wR, wI) * drummodel::kSnareWireGain * shelf.magnitude(noiseBand, 48000.0);
      dusk::glowDot(cv.dl, ImVec2(fToX(noiseBand), dbToY(20.0 * std::log10(std::max(1e-3, mC)))), cv.d(3.0f), T.mod, C.dark);
    }

    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.0f)), C.textFaint, "WIRE FILTER \xC2\xB7 TILT \xC2\xB7 MODES");
    char hdrR[36];
    const std::string nbS = drumFmtHz(noiseBand), tiS = drumFmtDb(tilt);
    std::snprintf(hdrR, sizeof hdrR, "%s \xC2\xB7 %s", nbS.c_str(), tiS.c_str());
    const ImVec2 rs = ui::TextSizeExact(hdrR);
    cv.dl->AddText(ImVec2(wp1.x - padR - rs.x, wp0.y + cv.d(4.0f)), T.mod, hdrR);
    ImGui::PopFont();
    cv.dl->PopClipRect();

    ImGui::SetCursorScreenPos(wp0);
    ImGui::InvisibleButton("##snare_spec_vis", ImVec2(ww, hh));
    if (ImGui::IsItemHovered()) a.setHint("Wires: the noise filter with Tilt (blue); body: the two shell tones (amber)");
  }

  // ---- Bottom Row: 3 Balanced Dusk Grid Synthesis Cards (y=262..526, h=264)
  // Card 1: DRUM SHELL BODY (x=12, w=274) — 6 params
  dusk::card(cv, 12, 262, 274, 264);
  dusk::cardStripe(cv, 12, 262, 274, T.hot);
  {
    char rBuf[32];
    std::snprintf(rBuf, sizeof rBuf, "%.0f \xC2\xB7 %.0f Hz", tune, mode2Hz);
    dusk::caption(cv, 24, 272, 250, "DRUM SHELL BODY", rBuf, T.hot);
  }
  dusk::tintKnob(a, t, cv, SnTune, 64, 294, 36, "Tune", 82, T.hot, true, drumFmtHz);
  dusk::tintKnob(a, t, cv, SnTone, 149, 294, 36, "Tone", 82, T.amberSoft, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, SnDecay, 234, 294, 36, "Body Decay", 82, T.hot, true, drumFmtMs);
  dusk::tintKnob(a, t, cv, SnHarmonics, 64, 374, 32, "Harmonics", 82, T.violet, false, drumFmtSignedPct);
  dusk::tintKnob(a, t, cv, SnSweep, 149, 374, 32, "Pitch Sweep", 82, T.amberSoft, false, drumFmtSt);
  dusk::tintKnob(a, t, cv, SnSweepTime, 234, 374, 32, "Sweep Time", 82, T.amberSoft, false, drumFmtMs);
  dusk::rule(cv, 24, 448, 250);
  {
    char shVal[36];
    std::snprintf(shVal, sizeof shVal, "%.0f + %.2f\xC3\x97 (%.0f Hz)", tune, drummodel::kSnareMode2, mode2Hz);
    dusk::readout(cv, 24, 458, 250, 24, "Dual Shell Mode", shVal, static_cast<float>(tone), T.hot, false);

    char hmVal[32];
    const int hp = static_cast<int>(std::lround(harm * 100.0));
    if (hp > 0) std::snprintf(hmVal, sizeof hmVal, "Bright Fold \xC2\xB7 +%d%%", hp);
    else if (hp < 0) std::snprintf(hmVal, sizeof hmVal, "Warm Sat \xC2\xB7 %d%%", hp);
    else std::snprintf(hmVal, sizeof hmVal, "Pure Shell \xC2\xB7 0%%");
    dusk::readout(cv, 24, 488, 250, 24, "Harmonic Shaper", hmVal, static_cast<float>((harm + 1.0) * 0.5), T.violet, true);
  }

  // Card 2: SNARE WIRES (x=294, w=248) — 5 params + Layer Balance meter
  dusk::card(cv, 294, 262, 248, 264);
  dusk::cardStripe(cv, 294, 262, 248, T.mod);
  dusk::caption(cv, 306, 272, 224, "SNARE WIRES", "BP + HP FILTER", T.mod);
  dusk::tintKnob(a, t, cv, SnSnappy, 342, 294, 34, "Snappy", 74, T.mod, true, drumFmtPct);
  dusk::tintKnob(a, t, cv, SnNoiseDecay, 418, 294, 34, "Noise Decay", 74, T.mod, false, drumFmtMs);
  dusk::tintKnob(a, t, cv, SnNoiseBand, 494, 294, 34, "Noise Band", 74, T.mod, true, drumFmtHz);
  dusk::tintKnob(a, t, cv, SnNoiseWidth, 368, 374, 32, "Noise Width", 88, T.mod, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, SnRing, 468, 374, 32, "Ring Mod", 88, T.violet, false, drumFmtPct);
  // Layer Balance well (x=306, y=452, w=224, h=60)
  {
    const auto sw = dusk::well(cv, 306, 452, 224, 60);
    const ImVec2 wp0 = sw.first, wp1 = sw.second;
    const float ww = wp1.x - wp0.x;
    const float padL = cv.d(8.0f), padR = cv.d(8.0f);
    const float bw = std::max(cv.d(20.0f), ww - padL - padR - cv.d(60.0f));
    const float bodyLvl = static_cast<float>(std::clamp(1.0 - snappy * 0.5, 0.0, 1.0));
    const float wireLvl = static_cast<float>(std::clamp(snappy * 1.15, 0.0, 1.0));
    const float barX = wp0.x + padL + cv.d(34.0f);
    const float yB = wp0.y + cv.d(22.0f), yW = wp0.y + cv.d(40.0f), barH = cv.d(8.0f);

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);
    ImGui::PushFont(app().fontMonoBold, cv.font(7.5f));
    char hdr[36];
    std::snprintf(hdr, sizeof hdr, "LAYER BALANCE \xC2\xB7 RING MOD %d%%", static_cast<int>(std::lround(ring * 100.0)));
    cv.dl->AddText(ImVec2(wp0.x + padL, wp0.y + cv.d(5.0f)), C.textFaint, hdr);

    cv.dl->AddText(ImVec2(wp0.x + padL, yB - cv.d(0.5f)), T.hot, "BODY");
    cv.dl->AddRectFilled(ImVec2(barX, yB), ImVec2(barX + bw, yB + barH), C.fieldBg, cv.d(2.0f));
    cv.dl->AddRect(ImVec2(barX, yB), ImVec2(barX + bw, yB + barH), C.fieldBorder, cv.d(2.0f), 0, 1.0f);
    if (bodyLvl > 0.01f)
      cv.dl->AddRectFilled(ImVec2(barX + 1.0f, yB + 1.0f), ImVec2(barX + 1.0f + (bw - 2.0f) * bodyLvl, yB + barH - 1.0f),
                           theme::withAlpha(T.hot, 0.88f), cv.d(1.5f));
    char bp[12];
    std::snprintf(bp, sizeof bp, "%d%%", static_cast<int>(std::lround(bodyLvl * 100.0)));
    const ImVec2 bps = ui::TextSizeExact(bp);
    cv.dl->AddText(ImVec2(wp1.x - padR - bps.x, yB - cv.d(0.5f)), T.hot, bp);

    cv.dl->AddText(ImVec2(wp0.x + padL, yW - cv.d(0.5f)), T.mod, "WIRE");
    cv.dl->AddRectFilled(ImVec2(barX, yW), ImVec2(barX + bw, yW + barH), C.fieldBg, cv.d(2.0f));
    cv.dl->AddRect(ImVec2(barX, yW), ImVec2(barX + bw, yW + barH), C.fieldBorder, cv.d(2.0f), 0, 1.0f);
    if (wireLvl > 0.01f)
      cv.dl->AddRectFilled(ImVec2(barX + 1.0f, yW + 1.0f), ImVec2(barX + 1.0f + (bw - 2.0f) * wireLvl, yW + barH - 1.0f),
                           theme::withAlpha(T.mod, 0.90f), cv.d(1.5f));
    char wp[12];
    std::snprintf(wp, sizeof wp, "%d%%", static_cast<int>(std::lround(snappy * 100.0)));
    const ImVec2 wps = ui::TextSizeExact(wp);
    cv.dl->AddText(ImVec2(wp1.x - padR - wps.x, yW - cv.d(0.5f)), T.mod, wp);
    ImGui::PopFont();
    cv.dl->PopClipRect();
  }

  // Card 3: TONE & OUTPUT (x=550, w=238) — 5 params
  dusk::card(cv, 550, 262, 238, 264);
  dusk::cardStripe(cv, 550, 262, 238, T.led);
  {
    char rBuf[32];
    const std::string tS = drumFmtDb(tilt);
    std::snprintf(rBuf, sizeof rBuf, "TILT %s", tS.c_str());
    dusk::caption(cv, 562, 272, 214, "TONE & OUTPUT", rBuf, T.led);
  }
  dusk::tintKnob(a, t, cv, SnTilt, 614, 294, 34, "Tone Tilt", 88, T.rose, true, drumFmtDb);
  dusk::tintKnob(a, t, cv, SnVelTone, 724, 294, 34, "Vel \xE2\x86\x92 Tone", 88, T.violet, false, drumFmtSignedPct);
  dusk::tintKnob(a, t, cv, SnClick, 596, 374, 32, "Click", 68, T.rose, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, SnPan, 669, 374, 32, "Pan", 66, T.neutral, false, drumFmtPan);
  dusk::tintKnob(a, t, cv, SnVolume, 742, 373, 34, "Volume", 68, T.led, true, drumFmtPct);
  dusk::rule(cv, 562, 448, 214);
  {
    char hsVal[32];
    const std::string tS = drumFmtDb(tilt);
    std::snprintf(hsVal, sizeof hsVal, "%s \xC2\xB7 Q 0.6", tS.c_str());
    dusk::readout(cv, 562, 458, 214, 24, "High Shelf (1 kHz)", hsVal, static_cast<float>((tilt + 12.0) / 24.0), T.rose, true);

    char stVal[28];
    std::snprintf(stVal, sizeof stVal, "1.5 ms \xC2\xB7 %d%%", static_cast<int>(std::lround(click * 100.0)));
    dusk::readout(cv, 562, 488, 214, 24, "Stick Attack", stVal, static_cast<float>(click), T.rose, false);
  }

  dusk::end(top);
}

namespace hatclap {
// ======================================================================= K-401 Batch 6 Option A: Hi-Hat & Clap (Unified 800 px Core Drum Suite)
// 100% theme::pal() + theme::litRole(theme::role::k*) compliant — zero hardcoded colour literals,
// clean in both Studio Dark and Studio Light, DSP-exact visualisers matching Generators.cpp & Dsp.h.
constexpr float kDrumSuiteW = 800.0f;
constexpr float kDrumSuiteH = 536.0f;

struct DrumAccents {
  ImU32 hot = 0;      // Primary metallic core / L micro-flam burst amber
  ImU32 accent = 0;   // Warm orange secondary partial / transient accent
  ImU32 mod = 0;      // Cyan filter / R stereo burst & bandpass
  ImU32 led = 0;      // Lime decay envelope / choke group / master output
  ImU32 rose = 0;     // Coral rose HP marker / stick click / hit falloff
  ImU32 violet = 0;   // Lavender-violet humanize jitter
  ImU32 neutral = 0;  // Machined steel pan dial
};

DrumAccents drumAccents(const dusk::Palette& c) {
  DrumAccents a;
  const ImU32 ink = theme::pal().ink;
  a.hot = c.hot;
  a.accent = theme::litRole(theme::role::kSlip);
  a.mod = c.dark ? c.mod : theme::mix(c.mod, ink, 0.16f);
  a.led = c.dark ? c.led : theme::mix(c.led, ink, 0.12f);
  a.rose = theme::mix(theme::litRole(theme::role::kLfo[7]), c.danger, 0.28f);
  const ImU32 rawViolet = theme::mix(theme::litRole(theme::role::kLfo[0]), theme::litRole(theme::role::kSlice), 0.42f);
  a.violet = c.dark ? rawViolet : theme::mix(rawViolet, ink, 0.20f);
  a.neutral = theme::mix(c.textDim, c.textHi, 0.35f);
  return a;
}

struct DrumSvfMag {
  double bp = 0.0;
  double hp = 0.0;
};

// Exact Zavalishin TPT SVF transfer magnitudes matching Dsp.h::Svf::set / process.
DrumSvfMag drumSvfMag(double f, double fc, double res01, double sr) {
  constexpr double kPi = 3.14159265358979323846;
  const double nyq = std::max(1000.0, sr * 0.49);
  const double g = std::tan(kPi * std::clamp(fc, 10.0, nyq) / sr);
  const double k = 2.0 - 1.98 * std::clamp(res01, 0.0, 1.0);
  const double u = std::tan(kPi * std::clamp(f, 10.0, nyq) / sr) / std::max(1e-9, g);
  const double dm = std::hypot(1.0 - u * u, k * u);
  return {u / std::max(1e-12, dm), (u * u) / std::max(1e-12, dm)};
}

std::string drumFmtHz(double hz) {
  char buf[28];
  if (hz >= 9995.0) std::snprintf(buf, sizeof buf, "%.1f kHz", hz / 1000.0);
  else if (hz >= 1000.0) std::snprintf(buf, sizeof buf, "%.2f kHz", hz / 1000.0);
  else std::snprintf(buf, sizeof buf, "%.0f Hz", hz);
  return buf;
}

std::string drumFmtHzShort(double hz) {
  char buf[28];
  if (hz >= 1000.0) std::snprintf(buf, sizeof buf, "%.1f kHz", hz / 1000.0);
  else std::snprintf(buf, sizeof buf, "%.0f Hz", hz);
  return buf;
}

std::string drumFmtTime(double sec, bool subMsPrecision = false) {
  char buf[28];
  if (sec < 0.00005) return "0 ms";
  if (sec < 0.995) {
    const double ms = sec * 1000.0;
    if (subMsPrecision || ms < 10.0) std::snprintf(buf, sizeof buf, "%.1f ms", ms);
    else std::snprintf(buf, sizeof buf, "%.0f ms", ms);
  } else {
    std::snprintf(buf, sizeof buf, "%.2f s", sec);
  }
  return buf;
}

std::string drumFmtPct(double v) {
  char buf[20];
  std::snprintf(buf, sizeof buf, "%.0f%%", std::clamp(v, 0.0, 1.0) * 100.0);
  return buf;
}

std::string drumFmtPan(double v) {
  if (std::fabs(v) < 0.005) return "C";
  char buf[24];
  const int pct = static_cast<int>(std::lround(std::fabs(v) * 100.0));
  std::snprintf(buf, sizeof buf, v > 0.0 ? "+%d%% R" : "-%d%% L", pct);
  return buf;
}

void drumTopStripe(const dusk::Canvas& cv, float x, float y, float w, ImU32 col) {
  cv.dl->AddRectFilled(cv.p(x + 1.0f, y + 1.0f), cv.p(x + w - 1.0f, y + 3.8f),
                       theme::withAlpha(col, cv.c.dark ? 0.84f : 0.90f), cv.d(3.5f), ImDrawFlags_RoundCornersTop);
}


void drumGlowDot(ImDrawList* dl, ImVec2 c, float r, ImU32 col, ImU32 wellBg, bool dark) {
  if (dark) dl->AddCircleFilled(c, r * 2.15f, theme::withAlpha(col, 0.22f), 18);
  dl->AddCircleFilled(c, r, wellBg, 16);
  dl->AddCircle(c, r, col, 16, std::max(1.4f, r * 0.56f));
}





// Semantic segmented selector supporting Toggle, Choice, and integer Linear params (e.g. 1..8 Hits) with undo.
bool drumSegParam(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                  const char* const* labels, int count, int minVal, ImU32 activeCol, float fontPt, int idSalt) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || count <= 0) return false;
  const int curVal = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(static_cast<double>(minVal)))), minVal, minVal + count - 1);
  const int curIdx = curVal - minVal;
  bool changed = false;
  ImGui::PushID(param + idSalt * 1000);
  const float cw = w / static_cast<float>(count);
  const float r = cv.d(3.0f);
  const ImU32 onTop = theme::mix(cv.c.dark ? theme::pal().surface800 : theme::pal().surface800, activeCol, cv.c.dark ? 0.24f : 0.16f);
  const ImU32 onBot = theme::mix(cv.c.dark ? theme::pal().surface900 : theme::pal().surface800, activeCol, cv.c.dark ? 0.14f : 0.09f);
  const ImU32 onBdr = theme::withAlpha(activeCol, cv.c.dark ? 0.72f : 0.85f);
  for (int i = 0; i < count; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < count ? 1.0f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##dsg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != curIdx) {
      a.doc.setParam(pid, static_cast<double>(minVal + i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == curIdx);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, onTop, onBot, r);
      cv.dl->AddRect(p0, p1, onBdr, r, 0, 1.0f);
      const float inset = cv.d(count > 4 ? 2.5f : 4.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + inset, p1.y - cv.d(2.8f)), ImVec2(p1.x - inset, p1.y - cv.d(1.0f)), activeCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const float fsz = cv.font(fontPt);
    ImGui::PushFont(on ? app().fontBold : nullptr, fsz);
    theme::centreText(cv.dl, ImGui::GetFont(), fsz, p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.2f) : 0.0f)),
                      on ? activeCol : (hov ? cv.c.text : cv.c.textDim), labels[i]);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + labels[i]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

// Deterministic xorshift32 noise matching Dsp.h::Noise::next() for visualiser preview.
struct DrumPreviewNoise {
  uint32_t s = 0x12345678u;
  explicit DrumPreviewNoise(uint32_t seed) : s(seed ? seed : 0x12345678u) {}
  float next() {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return static_cast<float>(static_cast<int32_t>(s)) / 2147483648.0f;
  }
};

// ======================================================================= Hi-Hat (gl.hat — Option A: Metallic Partial Cluster & Choke Lab)
void editorHatFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kGrow = kDrumHeadH - 34.0f;  // the header is taller than the strip the grid below was laid out under
  const dusk::Canvas top = dusk::begin(width, kDrumSuiteW, kDrumSuiteH + kGrow);
  const dusk::Canvas cv = drumBody(top, kGrow);
  const auto& C = cv.c;
  const DrumAccents A = drumAccents(C);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 48000.0;

  // Read all 11 real gl.hat parameters
  const double decay = std::clamp(static_cast<double>(val(st, HatDecay, 0.06f)), 0.01, 1.5);
  const double tone = std::clamp(static_cast<double>(val(st, HatTone, 8000.0f)), 3000.0, 16000.0);
  const bool open = bval(st, HatOpen, false);
  const double volume = std::clamp(static_cast<double>(val(st, HatVolume, 0.5f)), 0.0, 1.0);
  const double metal = std::clamp(static_cast<double>(val(st, HatMetal, 0.17f)), 0.0, 1.0);
  const double baseHz = std::clamp(static_cast<double>(val(st, HatBase, 205.0f)), 100.0, 800.0);
  const double hWidth = std::clamp(static_cast<double>(val(st, HatWidth, 0.5f)), 0.0, 1.0);
  const bool choke = ival(st, HatChoke, 1) >= 1;
  const double attack = std::clamp(static_cast<double>(val(st, HatAttack, 0.0f)), 0.0, 0.02);
  const double click = std::clamp(static_cast<double>(val(st, HatClick, 0.0f)), 0.0, 1.0);
  const double pan = std::clamp(static_cast<double>(val(st, HatPan, 0.0f)), -1.0, 1.0);
  (void)volume;

  static constexpr double kRatios[6] = {2.00, 3.00, 4.16, 5.43, 6.79, 8.21};
  const float normTone = static_cast<float>(std::clamp(std::log(tone / 3000.0) / std::log(16000.0 / 3000.0), 0.0, 1.0));
  const float normDecay = static_cast<float>(std::clamp(std::log(decay / 0.01) / std::log(1.5 / 0.01), 0.0, 1.0));

  // ---- Header: name, audition keyboard, output meters (the Closed / Open and Choke switches live in the Decay card)
  drumHeader(a, t, top, "AUDITION", A.hot);
  {
    const float outDb = dusk::tapPeakDb(t.tap(a));
    const float panBias = static_cast<float>(pan * 3.0);
    dusk::meterBar(top, 760, kDrumHeadY + 6, 6, kDrumHeadH - 12, outDb - std::max(0.0f, panBias), false, 48.0f);
    dusk::meterBar(top, 769, kDrumHeadY + 6, 6, kDrumHeadH - 12, outDb + std::min(0.0f, panBias), false, 48.0f);
  }

  // ---- Hero Visualiser Row (y=50..254, h=204)
  // Left Hero: 6-Osc Metallic Partials & Cascaded BP + HP SVF Spectrum (x=12, w=466)
  dusk::card(cv, 12, 50, 466, 204, true);
  {
    const auto wellR = dusk::well(cv, 22, 60, 446, 184);
    const ImVec2 wp0 = wellR.first, wp1 = wellR.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(28.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 350.0, kFMax = 20000.0;
    const double logRatio = std::log(kFMax / kFMin);
    auto fToX = [&](double f) {
      return wp0.x + padL + static_cast<float>(std::log(std::clamp(f, kFMin, kFMax) / kFMin) / logRatio) * pw;
    };
    auto dbToY = [&](double db) {
      return wp0.y + padT + (1.0f - static_cast<float>((std::clamp(db, -36.0, 12.0) + 36.0) / 48.0)) * ph;
    };
    const float yBot = wp0.y + padT + ph;

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);

    // Frequency grid & labels
    ImGui::PushFont(app().fontMono, cv.font(7.6f));
    static constexpr double kFreqTicks[6] = {500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0};
    static const char* kFreqLbls[6] = {"500", "1k", "2k", "4k", "8k", "16k"};
    for (int i = 0; i < 6; ++i) {
      const float x = fToX(kFreqTicks[i]);
      cv.dl->AddLine(ImVec2(x, wp0.y + padT), ImVec2(x, yBot), C.gridSub, 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kFreqLbls[i]);
      cv.dl->AddText(ImVec2(x - ts.x * 0.5f, wp1.y - cv.d(12.5f)), C.textFaint, kFreqLbls[i]);
    }
    static constexpr double kDbTicks[4] = {6.0, 0.0, -12.0, -24.0};
    static const char* kDbLbls[4] = {"+6", "0", "-12", "-24"};
    for (int i = 0; i < 4; ++i) {
      const float y = dbToY(kDbTicks[i]);
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, y), ImVec2(wp0.x + padL + pw, y),
                       i == 1 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.5f), 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kDbLbls[i]);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(3.5f) - ts.x, y - ts.y * 0.5f), C.textFaint, kDbLbls[i]);
    }
    ImGui::PopFont();

    // Exact cascaded HatGen SVF response: |H_bp(tone, 1 - width) * H_hp(0.9 * tone, 0.2)|
    const double hpHz = tone * 0.9;
    const double bpRes = 1.0 - hWidth;
    auto filtMag = [&](double f) {
      const double bp = drumSvfMag(f, tone, bpRes, sr).bp;
      const double hp = drumSvfMag(f, hpHz, 0.2, sr).hp;
      return bp * hp;
    };

    // Shaded attenuated sub-bronze zone below HP (0.9 * tone)
    const float xHp = fToX(hpHz);
    if (xHp > wp0.x + padL + 1.0f) {
      cv.dl->AddRectFilled(ImVec2(wp0.x + padL, wp0.y + padT), ImVec2(xHp, yBot),
                           theme::withAlpha(theme::pal().ink, C.dark ? 0.30f : 0.065f));
    }
    dusk::dashedLine(cv.dl, ImVec2(xHp, wp0.y + padT), ImVec2(xHp, yBot),
                     theme::withAlpha(A.rose, C.dark ? 0.65f : 0.80f), cv.d(2.5f), cv.d(2.5f), cv.d(1.0f));
    {
      char hpBuf[24];
      std::snprintf(hpBuf, sizeof hpBuf, "HP %.1fk", hpHz / 1000.0);
      ImGui::PushFont(app().fontMono, cv.font(7.6f));
      const ImVec2 hsz = ui::TextSizeExact(hpBuf);
      const bool leftSide = (xHp - (wp0.x + padL)) > (hsz.x + cv.d(12.0f));
      const float hx = leftSide ? (xHp - cv.d(4.0f) - hsz.x) : (xHp + cv.d(4.0f));
      cv.dl->AddText(ImVec2(hx, wp0.y + padT + cv.d(2.5f)), A.rose, hpBuf);
      ImGui::PopFont();
    }

    // 6-oscillator inharmonic square-wave bank stems (odd harmonics 1x..15x)
    const float metalVis = static_cast<float>(0.22 + 0.78 * metal);
    for (int idx = 0; idx < 6; ++idx) {
      const double f0 = baseHz * kRatios[idx];
      const ImU32 stemCol = (idx % 2 == 0) ? A.hot : A.accent;
      for (int h = 1; h <= 15; h += 2) {
        const double f = f0 * static_cast<double>(h);
        if (f < kFMin || f > kFMax) continue;
        const float x = fToX(f);
        const double rawDb = 20.0 * std::log10(1.0 / static_cast<double>(h)) - 2.0;
        const double filtDb = rawDb + 20.0 * std::log10(std::max(1e-3, filtMag(f)));
        if (h == 1) {
          const float yRaw = dbToY(rawDb - 8.0);
          dusk::dashedLine(cv.dl, ImVec2(x, yBot), ImVec2(x, yRaw),
                           theme::withAlpha(A.hot, (C.dark ? 0.32f : 0.44f) * metalVis), cv.d(2.0f), cv.d(1.8f), cv.d(1.5f));
          cv.dl->AddCircleFilled(ImVec2(x, yRaw), cv.d(2.0f), theme::withAlpha(A.hot, (C.dark ? 0.65f : 0.78f) * metalVis), 10);
        }
        if (filtDb > -35.0 && metal > 0.005) {
          const float yF = dbToY(filtDb + 4.0);
          const float th = cv.d(h <= 5 ? 1.85f : 1.25f);
          cv.dl->AddLine(ImVec2(x, yBot), ImVec2(x, yF), theme::withAlpha(stemCol, (C.dark ? 0.86f : 0.90f) * metalVis), th);
        }
      }
    }

    // Cascaded BP + HP transfer curve + fill + peak dot
    constexpr int kN = 128;
    ImVec2 pts[kN + 1];
    float peakX = fToX(tone), peakY = dbToY(0.0);
    double peakDb = -99.0;
    for (int i = 0; i <= kN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double db = 20.0 * std::log10(std::max(1e-3, filtMag(f)));
      const float x = wp0.x + padL + static_cast<float>(u) * pw;
      const float y = dbToY(db);
      pts[i] = ImVec2(x, y);
      if (db > peakDb) {
        peakDb = db;
        peakX = x;
        peakY = y;
      }
    }
    dusk::fillUnder(cv.dl, pts, kN + 1, yBot, A.mod, C.dark ? 0.24f : 0.14f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, pts, kN + 1, A.mod, cv.d(1.75f), C.dark);
    drumGlowDot(cv.dl, ImVec2(peakX, peakY), cv.d(3.0f), A.mod, C.wellBg, C.dark);

    // Scope header captions
    char rightHdr[48];
    std::snprintf(rightHdr, sizeof rightHdr, "%s \xC2\xB7 %.0f%% METAL", drumFmtHzShort(tone).c_str(), metal * 100.0);
    ImGui::PushFont(app().fontMonoBold, cv.font(8.0f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.5f)), C.textFaint,
                   "6-OSC METALLIC PARTIALS \xC2\xB7 CASCADED BP + HP");
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(8.0f));
    const ImVec2 rsz = ui::TextSizeExact(rightHdr);
    cv.dl->AddText(ImVec2(wp1.x - padR - rsz.x, wp0.y + cv.d(4.5f)), A.hot, rightHdr);
    ImGui::PopFont();

    cv.dl->PopClipRect();
  }

  // Right Hero: Closed vs Open (6x) Decay Envelope & Choke Gate (x=486, w=302)
  dusk::card(cv, 486, 50, 302, 204, false);
  {
    const auto wellR = dusk::well(cv, 496, 60, 282, 184);
    const ImVec2 wp0 = wellR.first, wp1 = wellR.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(32.0f), padR = cv.d(10.0f), padT = cv.d(22.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const double dur = decay <= 0.095 ? 0.42 : (decay <= 0.24 ? 0.84 : 1.68);
    auto tToX = [&](double sec) { return wp0.x + padL + static_cast<float>(std::clamp(sec / dur, 0.0, 1.0)) * pw; };
    auto aToY = [&](double amp) { return wp0.y + padT + cv.d(4.0f) + (1.0f - static_cast<float>(std::clamp(amp, 0.0, 1.0))) * (ph - cv.d(4.0f)); };
    const float yBot = wp0.y + padT + ph;

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);

    // Time grid & amplitude ticks
    ImGui::PushFont(app().fontMono, cv.font(7.5f));
    const double step = dur <= 0.45 ? 0.10 : (dur <= 0.90 ? 0.20 : 0.40);
    for (int i = 0; i <= 4; ++i) {
      const double tm = i * step;
      if (tm > dur + 1e-6) break;
      const float x = tToX(tm);
      cv.dl->AddLine(ImVec2(x, wp0.y + padT), ImVec2(x, yBot), C.gridSub, 1.0f);
      char tb[16];
      if (tm >= 0.995) std::snprintf(tb, sizeof tb, "%.1fs", tm);
      else std::snprintf(tb, sizeof tb, "%.0f ms", tm * 1000.0);
      const ImVec2 ts = ui::TextSizeExact(tb);
      const float tx = (i == 0) ? x : (i == 4 ? x - ts.x : x - ts.x * 0.5f);
      cv.dl->AddText(ImVec2(tx, wp1.y - cv.d(12.5f)), C.textFaint, tb);
    }
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, aToY(0.5)), ImVec2(wp0.x + padL + pw, aToY(0.5)), C.gridLine, cv.d(2.0f), cv.d(3.5f), 1.0f);
    {
      const ImVec2 s1 = ui::TextSizeExact("1.0");
      const ImVec2 s5 = ui::TextSizeExact("0.5");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - s1.x, aToY(1.0) - s1.y * 0.5f), C.textFaint, "1.0");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - s5.x, aToY(0.5) - s5.y * 0.5f), C.textFaint, "0.5");
    }
    ImGui::PopFont();

    // Closed vs Open (6x) envelopes with exact attack ramp & choke gate
    const double chokeT = dur * 0.43;
    constexpr int kEnvN = 112;
    std::vector<ImVec2> openPre, openPost, closedPts, openAll;
    openPre.reserve(kEnvN + 2);
    openPost.reserve(kEnvN + 2);
    closedPts.reserve(kEnvN + 2);
    openAll.reserve(kEnvN + 2);
    auto evalEnv = [&](double sec, double decSec) {
      double env = std::exp(-sec / (decSec * 0.35));
      if (attack > 1e-6 && sec < attack) env *= sec / attack;
      return env;
    };
    for (int i = 0; i <= kEnvN; ++i) {
      const double tm = (static_cast<double>(i) / static_cast<double>(kEnvN)) * dur;
      const float x = tToX(tm);
      const double aOpen = evalEnv(tm, decay * 6.0);
      const double aClosed = evalEnv(tm, decay);
      openAll.emplace_back(x, aToY(aOpen));
      if (tm <= chokeT) openPre.emplace_back(x, aToY(aOpen));
      else openPost.emplace_back(x, aToY(aOpen));
      closedPts.emplace_back(x, aToY(aClosed));
    }

    if (!open) {
      // Closed active (amber glow), Open reference (dashed cyan, cut by choke if enabled)
      if (choke) {
        for (size_t i = 0; i + 1 < openPre.size(); i += 2)
          cv.dl->AddLine(openPre[i], openPre[i + 1], A.mod, cv.d(1.45f));
        for (size_t i = 0; i + 1 < openPost.size(); i += 3)
          cv.dl->AddLine(openPost[i], openPost[i + 1], theme::withAlpha(C.textFaint, 0.48f), cv.d(1.0f));
      } else {
        for (size_t i = 0; i + 1 < openAll.size(); i += 2)
          cv.dl->AddLine(openAll[i], openAll[i + 1], A.mod, cv.d(1.45f));
      }
      dusk::fillUnder(cv.dl, closedPts.data(), static_cast<int>(closedPts.size()), yBot, A.hot, C.dark ? 0.26f : 0.15f, 0.0f, wp0.y + padT);
      dusk::glowPoly(cv.dl, closedPts.data(), static_cast<int>(closedPts.size()), A.hot, cv.d(1.85f), C.dark);
    } else {
      // Open active (amber glow up to choke gate if choke enabled), Closed dashed reference
      for (size_t i = 0; i + 1 < closedPts.size(); i += 2)
        cv.dl->AddLine(closedPts[i], closedPts[i + 1], theme::withAlpha(A.mod, 0.80f), cv.d(1.3f));
      const auto& activePts = choke ? openPre : openAll;
      dusk::fillUnder(cv.dl, activePts.data(), static_cast<int>(activePts.size()), yBot, A.hot, C.dark ? 0.26f : 0.15f, 0.0f, wp0.y + padT);
      dusk::glowPoly(cv.dl, activePts.data(), static_cast<int>(activePts.size()), A.hot, cv.d(1.85f), C.dark);
      if (choke) {
        for (size_t i = 0; i + 1 < openPost.size(); i += 3)
          cv.dl->AddLine(openPost[i], openPost[i + 1], theme::withAlpha(C.textFaint, 0.48f), cv.d(1.0f));
      }
    }

    // Choke cut vertical gate line & label (or FREE RING badge when choke == None)
    const float xChk = tToX(chokeT);
    const float yChk = aToY(evalEnv(chokeT, decay * 6.0));
    if (choke) {
      dusk::dashedLine(cv.dl, ImVec2(xChk, wp0.y + padT), ImVec2(xChk, yBot),
                       theme::withAlpha(A.led, C.dark ? 0.82f : 0.90f), cv.d(2.0f), cv.d(2.2f), cv.d(1.1f));
      cv.dl->AddLine(ImVec2(xChk, yChk), ImVec2(xChk + cv.d(3.0f), yBot), open ? A.hot : A.mod, cv.d(1.5f));
      drumGlowDot(cv.dl, ImVec2(xChk, yChk), cv.d(2.6f), A.led, C.wellBg, C.dark);
      ImGui::PushFont(app().fontMonoBold, cv.font(7.6f));
      cv.dl->AddText(ImVec2(xChk + cv.d(5.0f), wp0.y + padT + cv.d(6.0f)), A.led, "CHOKE");
      ImGui::PopFont();
      ImGui::PushFont(app().fontMono, cv.font(7.3f));
      cv.dl->AddText(ImVec2(xChk + cv.d(5.0f), wp0.y + padT + cv.d(15.5f)), C.textDim, "GROUP");
      ImGui::PopFont();
    } else {
      ImGui::PushFont(app().fontMono, cv.font(7.4f));
      cv.dl->AddText(ImVec2(xChk + cv.d(4.0f), wp0.y + padT + cv.d(6.0f)), C.textFaint, "FREE RING");
      ImGui::PopFont();
    }

    // Stick click impulse at t=0..1 ms
    const float clkAmp = static_cast<float>(click > 0.005 ? (0.24 + click * 0.68) : 0.14);
    cv.dl->AddLine(ImVec2(wp0.x + padL + cv.d(1.0f), yBot), ImVec2(wp0.x + padL + cv.d(1.0f), aToY(clkAmp)),
                   theme::withAlpha(A.rose, click > 0.005 ? 0.92f : 0.35f), cv.d(2.1f));

    // Attack peak glow dot
    drumGlowDot(cv.dl, ImVec2(tToX(attack), aToY(1.0)), cv.d(2.6f), A.hot, C.wellBg, C.dark);

    // Scope header captions
    char envHdr[64], atkHdr[24];
    std::snprintf(envHdr, sizeof envHdr, "CLOSED (%s) \xC2\xB7 OPEN 6\xC3\x97 (%s)",
                  drumFmtTime(decay).c_str(), drumFmtTime(decay * 6.0).c_str());
    std::snprintf(atkHdr, sizeof atkHdr, "ATK %s", drumFmtTime(attack, true).c_str());
    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.5f)), C.textFaint, envHdr);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    const ImVec2 asz = ui::TextSizeExact(atkHdr);
    cv.dl->AddText(ImVec2(wp1.x - padR - asz.x, wp0.y + cv.d(4.5f)), A.hot, atkHdr);
    ImGui::PopFont();

    cv.dl->PopClipRect();
  }

  // ---- Bottom Row: 3 Dusk Grid Synthesis Modules (y=262..526, h=264)
  // Card 1: 6-OSC METALLIC CORE (x=12, w=274)
  dusk::card(cv, 12, 262, 274, 264);
  drumTopStripe(cv, 12, 262, 274, A.hot);
  {
    char baseBuf[24];
    std::snprintf(baseBuf, sizeof baseBuf, "%.0f Hz BASE", baseHz);
    dusk::caption(cv, 24, 272, 250, "6-OSC METALLIC CORE", baseBuf, A.hot);
  }
  dusk::tintKnob(a, t, cv, HatBase, 86, 294, 40, "Base Freq", 98, A.hot, true, drumFmtHz);
  dusk::tintKnob(a, t, cv, HatMetal, 212, 294, 40, "Metal", 98, A.hot, true, drumFmtPct);
  dusk::rule(cv, 24, 372, 250);
  dusk::caption(cv, 24, 380, 250, "INHARMONIC PARTIAL BANK", "6 SQUARES", C.textFaint);
  // 2x3 live 6-oscillator frequency readout grid
  {
    const float gx = 24.0f, gy = 398.0f, gw = 250.0f, gapX = 6.0f, gapY = 5.0f, cellH = 24.0f;
    const float cw = (gw - gapX) * 0.5f;
    for (int i = 0; i < 6; ++i) {
      const int col = i % 2, row = i / 2;
      const float cx0 = gx + static_cast<float>(col) * (cw + gapX);
      const float cy0 = gy + static_cast<float>(row) * (cellH + gapY);
      char ratLbl[16];
      std::snprintf(ratLbl, sizeof ratLbl, "%.2f\xC3\x97", kRatios[i]);
      const std::string hzVal = drumFmtHz(baseHz * kRatios[i]);
      const float fill = 0.35f + (static_cast<float>(i) / 6.0f) * 0.60f;
      dusk::readout(cv, cx0, cy0, cw, cellH, ratLbl, hzVal.c_str(), fill, (i % 2 == 0) ? A.hot : A.accent, false, A.hot);
    }
  }
  {
    char mixVal[40];
    const int mPct = static_cast<int>(std::lround(metal * 100.0));
    std::snprintf(mixVal, sizeof mixVal, "%d%% Metal \xC2\xB7 %d%% Noise", mPct, 100 - mPct);
    dusk::readout(cv, 24, 490, 250, 24, "Metal \xE2\x86\x94 Noise Mix", mixVal, static_cast<float>(metal), A.hot);
  }

  // Card 2: FILTER & TRANSIENT (x=294, w=248)
  dusk::card(cv, 294, 262, 248, 264);
  drumTopStripe(cv, 294, 262, 248, A.mod);
  dusk::caption(cv, 306, 272, 224, "FILTER & TRANSIENT", "BAND + HIGH PASS", A.mod);
  dusk::tintKnob(a, t, cv, HatTone, 362, 294, 38, "Tone", 94, A.mod, true, drumFmtHzShort);
  dusk::tintKnob(a, t, cv, HatWidth, 474, 294, 38, "Width", 94, A.mod, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, HatAttack, 362, 378, 32, "Attack", 94, A.accent, false, [](double v) { return drumFmtTime(v, true); });
  dusk::tintKnob(a, t, cv, HatClick, 474, 378, 32, "Click", 94, A.rose, false, drumFmtPct);
  dusk::rule(cv, 306, 450, 224);
  {
    const std::string hpVal = drumFmtHz(tone * 0.9);
    dusk::readout(cv, 306, 460, 224, 22, "HP Cutoff (0.9\xC3\x97 Tone)", hpVal.c_str(), normTone, A.mod);
    char clkVal[28];
    std::snprintf(clkVal, sizeof clkVal, "1.0 ms \xC2\xB7 %.0f%%", click * 100.0);
    dusk::readout(cv, 306, 490, 224, 24, "Stick Impulse", clkVal, static_cast<float>(click), A.rose);
  }

  // Card 3: DECAY, CHOKE & OUT (x=550, w=238)
  dusk::card(cv, 550, 262, 238, 264);
  drumTopStripe(cv, 550, 262, 238, A.led);
  {
    char decHdr[36];
    std::snprintf(decHdr, sizeof decHdr, "%s \xC2\xB7 %s", open ? "OPEN" : "CLOSED",
                  drumFmtTime(open ? decay * 6.0 : decay).c_str());
    dusk::caption(cv, 562, 272, 214, "DECAY, CHOKE & OUT", decHdr, A.led);
  }
  dusk::tintKnob(a, t, cv, HatDecay, 598, 294, 34, "Decay", 68, A.hot, true, [](double v) { return drumFmtTime(v, false); });
  dusk::tintKnob(a, t, cv, HatPan, 669, 294, 34, "Pan", 68, A.neutral, false, drumFmtPan);
  dusk::tintKnob(a, t, cv, HatVolume, 740, 294, 34, "Volume", 68, A.led, true, drumFmtPct);
  dusk::rule(cv, 562, 372, 214);
  dusk::caption(cv, 562, 380, 214, "HAT ARTICULATION", "6\xC3\x97 OPEN", C.textFaint);
  static const char* kHatModeCard[2] = {"Closed (1\xC3\x97)", "Open (6\xC3\x97)"};
  drumSegParam(a, t, cv, HatOpen, 562, 398, 214, 24, kHatModeCard, 2, 0, A.hot, 9.2f, 2);
  static const char* kHatChokeCard[2] = {"Choke: None", "Choke: Group"};
  drumSegParam(a, t, cv, HatChoke, 562, 430, 214, 24, kHatChokeCard, 2, 0, A.led, 9.2f, 2);
  {
    const std::string openTail = drumFmtTime(decay * 6.0);
    dusk::readout(cv, 562, 462, 214, 21, "Open Tail Equiv.", openTail.c_str(), normDecay, A.mod);
    dusk::readout(cv, 562, 491, 214, 23, "Voice Policy", choke ? "Mono Choke Grp" : "Poly Free Ring",
                   choke ? 1.0f : 0.34f, choke ? A.led : A.mod);
  }

  dusk::end(top);
}

// ======================================================================= Clap (gl.clap — Option A: Multi-Tap Burst & Stereo Bandpass Lab)
void editorClapFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  constexpr float kGrow = kDrumHeadH - 34.0f;  // the header is taller than the strip the grid below was laid out under
  const dusk::Canvas top = dusk::begin(width, kDrumSuiteW, kDrumSuiteH + kGrow);
  const dusk::Canvas cv = drumBody(top, kGrow);
  const auto& C = cv.c;
  const DrumAccents A = drumAccents(C);
  const double sr = a.engine.sampleRate() > 0.0 ? a.engine.sampleRate() : 48000.0;

  // Read all 11 real gl.clap parameters
  const double decay = std::clamp(static_cast<double>(val(st, ClapDecay, 0.25f)), 0.05, 1.0);
  const double spread = std::clamp(static_cast<double>(val(st, ClapSpread, 0.011f)), 0.004, 0.03);
  const double tone = std::clamp(static_cast<double>(val(st, ClapTone, 1300.0f)), 500.0, 5000.0);
  const double volume = std::clamp(static_cast<double>(val(st, ClapVolume, 0.7f)), 0.0, 1.0);
  const int hits = std::clamp(ival(st, ClapHits, 3), 1, 8);
  const double hitDecay = std::clamp(static_cast<double>(val(st, ClapHitDecay, 0.0035f)), 0.002, 0.05);
  const double falloff = std::clamp(static_cast<double>(val(st, ClapFalloff, 0.0f)), 0.0, 1.0);
  const double cWidth = std::clamp(static_cast<double>(val(st, ClapWidth, 0.5f)), 0.0, 1.0);
  const double stereo = std::clamp(static_cast<double>(val(st, ClapStereo, 0.0f)), 0.0, 1.0);
  const double humanize = std::clamp(static_cast<double>(val(st, ClapHumanize, 0.0f)), 0.0, 1.0);
  const double pan = std::clamp(static_cast<double>(val(st, ClapPan, 0.0f)), -1.0, 1.0);
  (void)volume;

  const float normTone = static_cast<float>(std::clamp(std::log(tone / 500.0) / std::log(5000.0 / 500.0), 0.0, 1.0));
  const float normDecay = static_cast<float>(std::clamp(std::log(decay / 0.05) / std::log(1.0 / 0.05), 0.0, 1.0));
  const double bpRes = std::clamp(1.1 * (1.0 - cWidth), 0.0, 1.0);

  // Exact ClapGen staggered multi-tap model (Generators.cpp lines 1931..1965)
  static constexpr double kJitSeed[8] = {0.0, -0.44, 0.66, -0.31, 0.52, -0.58, 0.36, -0.45};
  struct ClapTap {
    int b = 0;
    double tb = 0.0;
    double nom = 0.0;
    double amp = 1.0;
    double gL = 1.0;
    double gR = 1.0;
    bool isRight = false;
  };
  ClapTap taps[8];
  double tailStart = 0.0;
  for (int b = 0; b < hits; ++b) {
    const double jit = kJitSeed[b] * 0.3 * humanize;
    const double nom = static_cast<double>(b) * spread;
    const double tb = std::max(0.0, nom * (1.0 + jit));
    const double amp = std::pow(1.0 - falloff, static_cast<double>(b));
    const double side = ((b % 2) != 0 ? 1.0 : -1.0) * stereo;
    const double gL = amp * (1.0 - std::max(0.0, side));
    const double gR = amp * (1.0 + std::min(0.0, side));
    taps[b] = ClapTap{b, tb, nom, amp, gL, gR, (b % 2) != 0};
    tailStart = std::max(tailStart, tb);
  }
  auto evalClapEnv = [&](double sec, double& envL, double& envR, double& tail) {
    envL = 0.0;
    envR = 0.0;
    for (int b = 0; b < hits; ++b) {
      const double dt = sec - taps[b].tb;
      if (dt < 0.0) continue;
      const double e = std::exp(-dt / hitDecay);
      envL = std::max(envL, e * taps[b].gL);
      envR = std::max(envR, e * taps[b].gR);
    }
    const double tt = sec - tailStart;
    tail = tt >= 0.0 ? std::exp(-tt / (decay * 0.35)) * 0.85 : 0.0;
    envL = std::max(envL, tail);
    envR = std::max(envR, tail);
  };

  // ---- Header: name, audition keyboard, output meters (the hit count and stereo amount live in their cards)
  drumHeader(a, t, top, "AUDITION", A.hot);
  {
    const float outDb = dusk::tapPeakDb(t.tap(a));
    const float panBias = static_cast<float>(pan * 3.0);
    dusk::meterBar(top, 760, kDrumHeadY + 6, 6, kDrumHeadH - 12, outDb - std::max(0.0f, panBias), false, 48.0f);
    dusk::meterBar(top, 769, kDrumHeadY + 6, 6, kDrumHeadH - 12, outDb + std::min(0.0f, panBias), false, 48.0f);
  }

  // ---- Hero Visualiser Row (y=50..254, h=204)
  // Left Hero: Staggered Multi-Tap Micro-Flam Burst Timeline + Reverberant Tail (x=12, w=466)
  dusk::card(cv, 12, 50, 466, 204, true);
  {
    const auto wellR = dusk::well(cv, 22, 60, 446, 184);
    const ImVec2 wp0 = wellR.first, wp1 = wellR.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(32.0f), padR = cv.d(10.0f), padT = cv.d(22.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    const double dur = (tailStart + decay * 0.45) <= 0.25 ? 0.26 : ((tailStart + decay * 0.45) <= 0.44 ? 0.45 : 0.65);
    const float cy = wp0.y + padT + ph * 0.56f;
    const float topY = wp0.y + padT + cv.d(5.0f);
    const float ampH = ph * 0.40f;
    const float yBot = wp0.y + padT + ph;
    auto tToX = [&](double sec) { return wp0.x + padL + static_cast<float>(std::clamp(sec / dur, 0.0, 1.0)) * pw; };
    auto eToY = [&](double e) { return cy - static_cast<float>(std::clamp(e, 0.0, 1.0)) * (cy - topY); };

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);

    // Time grid & amplitude ticks
    ImGui::PushFont(app().fontMono, cv.font(7.5f));
    const double step = dur <= 0.30 ? 0.05 : (dur <= 0.50 ? 0.10 : 0.15);
    for (int i = 0; i <= 5; ++i) {
      const double tm = i * step;
      if (tm > dur + 1e-6) break;
      const float x = tToX(tm);
      cv.dl->AddLine(ImVec2(x, wp0.y + padT), ImVec2(x, yBot), C.gridSub, 1.0f);
      char tb[16];
      std::snprintf(tb, sizeof tb, "%.0f ms", tm * 1000.0);
      const ImVec2 ts = ui::TextSizeExact(tb);
      const float tx = (i == 0) ? x : (tm >= dur - step * 0.4 ? x - ts.x : x - ts.x * 0.5f);
      cv.dl->AddText(ImVec2(tx, wp1.y - cv.d(12.5f)), C.textFaint, tb);
    }
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, cy), ImVec2(wp0.x + padL + pw, cy), C.gridLine, cv.d(2.0f), cv.d(3.5f), 1.0f);
    {
      const ImVec2 s1 = ui::TextSizeExact("1.0");
      const ImVec2 s0 = ui::TextSizeExact("0");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - s1.x, topY - s1.y * 0.5f), C.textFaint, "1.0");
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(6.0f) - s0.x, cy - s0.y * 0.5f), C.textFaint, "0");
    }
    ImGui::PopFont();

    // Shaded micro-flam burst region (0..tailStart) + dashed green launch gate
    const float xTail = tToX(tailStart);
    if (xTail > wp0.x + padL + 1.0f) {
      cv.dl->AddRectFilled(ImVec2(wp0.x + padL, wp0.y + padT), ImVec2(xTail, yBot),
                           theme::withAlpha(A.hot, C.dark ? 0.075f : 0.09f));
    }
    dusk::dashedLine(cv.dl, ImVec2(xTail, wp0.y + padT), ImVec2(xTail, yBot),
                     theme::withAlpha(A.led, C.dark ? 0.76f : 0.85f), cv.d(2.5f), cv.d(2.5f), cv.d(1.0f));

    // Simulated filtered noise waveform modulated by ClapGen L/R envelopes
    DrumPreviewNoise nzL(0xC1A97101u), nzR(0xC1A97177u);
    constexpr int kWaveM = 280;
    ImVec2 wL[kWaveM + 1], wR[kWaveM + 1];
    for (int i = 0; i <= kWaveM; ++i) {
      const double tm = (static_cast<double>(i) / static_cast<double>(kWaveM)) * dur;
      const float x = tToX(tm);
      double eL = 0.0, eR = 0.0, tl = 0.0;
      evalClapEnv(tm, eL, eR, tl);
      const float n1 = (nzL.next() + nzL.next()) * 0.5f;
      const float n2 = (nzR.next() + nzR.next()) * 0.5f;
      wL[i] = ImVec2(x, cy - n1 * static_cast<float>(eL) * ampH);
      wR[i] = ImVec2(x, cy - n2 * static_cast<float>(eR) * ampH);
    }
    cv.dl->AddPolyline(wR, kWaveM + 1, theme::withAlpha(A.mod, C.dark ? 0.44f : 0.52f), 0, cv.d(0.9f));
    cv.dl->AddPolyline(wL, kWaveM + 1, theme::withAlpha(A.hot, C.dark ? 0.54f : 0.62f), 0, cv.d(1.0f));

    // Sorted timestamps injecting exact tap onsets (sub-pixel locked burst spike crests!)
    std::vector<double> ts;
    ts.reserve(240 + 24);
    for (int i = 0; i <= 210; ++i) ts.push_back((static_cast<double>(i) / 210.0) * dur);
    for (int b = 0; b < hits; ++b) {
      if (taps[b].tb > 0.0002 && taps[b].tb < dur) ts.push_back(taps[b].tb - 0.00015);
      if (taps[b].tb <= dur) ts.push_back(std::min(dur, taps[b].tb + 0.00001));
    }
    if (tailStart > 0.0002 && tailStart < dur) ts.push_back(tailStart - 0.00015);
    if (tailStart <= dur) ts.push_back(std::min(dur, tailStart + 0.00001));
    std::sort(ts.begin(), ts.end());

    std::vector<ImVec2> envPtsL, envPtsR, tailPts;
    envPtsL.reserve(ts.size());
    envPtsR.reserve(ts.size());
    tailPts.reserve(ts.size());
    for (double tm : ts) {
      const float x = tToX(tm);
      double eL = 0.0, eR = 0.0, tl = 0.0;
      evalClapEnv(tm, eL, eR, tl);
      envPtsL.emplace_back(x, eToY(eL));
      envPtsR.emplace_back(x, eToY(eR));
      if (tm >= tailStart) tailPts.emplace_back(x, eToY(tl));
    }
    dusk::glowPoly(cv.dl, envPtsR.data(), static_cast<int>(envPtsR.size()), A.mod, cv.d(1.45f), C.dark);
    dusk::fillUnder(cv.dl, envPtsL.data(), static_cast<int>(envPtsL.size()), cy, A.hot, C.dark ? 0.24f : 0.14f, 0.0f, topY);
    dusk::glowPoly(cv.dl, envPtsL.data(), static_cast<int>(envPtsL.size()), A.hot, cv.d(1.7f), C.dark);
    for (size_t i = 0; i + 1 < tailPts.size(); i += 2)
      cv.dl->AddLine(tailPts[i], tailPts[i + 1], theme::withAlpha(A.led, C.dark ? 0.85f : 0.92f), cv.d(1.3f));

    // Analytical tap peak dots H1..Hn
    for (int b = 0; b < hits; ++b) {
      if (taps[b].tb > dur) continue;
      const float x = tToX(taps[b].tb) + (b == 0 ? cv.d(1.0f) : 0.0f);
      const float y = eToY(taps[b].amp);
      const ImU32 dcol = (taps[b].isRight && stereo > 0.02) ? A.mod : A.hot;
      drumGlowDot(cv.dl, ImVec2(x, y), cv.d(2.4f), dcol, C.wellBg, C.dark);
    }

    // Scope header captions
    char leftHdr[72], rightHdr[48];
    std::snprintf(leftHdr, sizeof leftHdr, "%d-TAP MICRO-FLAM BURSTS (L AMBER \xC2\xB7 R CYAN) + TAIL", hits);
    std::snprintf(rightHdr, sizeof rightHdr, "SPREAD %.1f ms \xC2\xB7 TAIL %s", spread * 1000.0, drumFmtTime(decay).c_str());
    ImGui::PushFont(app().fontMonoBold, cv.font(7.9f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.5f)), C.textFaint, leftHdr);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.9f));
    const ImVec2 rsz = ui::TextSizeExact(rightHdr);
    cv.dl->AddText(ImVec2(wp1.x - padR - rsz.x, wp0.y + cv.d(4.5f)), A.hot, rightHdr);
    ImGui::PopFont();

    cv.dl->PopClipRect();
  }

  // Right Hero: Stereo Bandpass Body Spectrum (bp @ tone, bp2 @ 1.07 * tone) (x=486, w=302)
  dusk::card(cv, 486, 50, 302, 204, false);
  {
    const auto wellR = dusk::well(cv, 496, 60, 282, 184);
    const ImVec2 wp0 = wellR.first, wp1 = wellR.second;
    const float ww = wp1.x - wp0.x, hh = wp1.y - wp0.y;
    const float padL = cv.d(26.0f), padR = cv.d(8.0f), padT = cv.d(20.0f), padB = cv.d(16.0f);
    const float pw = std::max(1.0f, ww - padL - padR), ph = std::max(1.0f, hh - padT - padB);
    constexpr double kFMin = 150.0, kFMax = 12000.0;
    const double logRatio = std::log(kFMax / kFMin);
    auto fToX = [&](double f) {
      return wp0.x + padL + static_cast<float>(std::log(std::clamp(f, kFMin, kFMax) / kFMin) / logRatio) * pw;
    };
    auto dbToY = [&](double db) {
      return wp0.y + padT + (1.0f - static_cast<float>((std::clamp(db, -24.0, 12.0) + 24.0) / 36.0)) * ph;
    };
    const float yBot = wp0.y + padT + ph;

    cv.dl->PushClipRect(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp1.y - 1.0f), true);

    ImGui::PushFont(app().fontMono, cv.font(7.5f));
    static constexpr double kFTicks[6] = {250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0};
    static const char* kFLbls[6] = {"250", "500", "1k", "2k", "4k", "8k"};
    for (int i = 0; i < 6; ++i) {
      const float x = fToX(kFTicks[i]);
      cv.dl->AddLine(ImVec2(x, wp0.y + padT), ImVec2(x, yBot), C.gridSub, 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kFLbls[i]);
      cv.dl->AddText(ImVec2(x - ts.x * 0.5f, wp1.y - cv.d(12.5f)), C.textFaint, kFLbls[i]);
    }
    static constexpr double kDbTicks[4] = {6.0, 0.0, -12.0, -24.0};
    static const char* kDbLbls[4] = {"+6", "0", "-12", "-24"};
    for (int i = 0; i < 4; ++i) {
      const float y = dbToY(kDbTicks[i]);
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, y), ImVec2(wp0.x + padL + pw, y),
                       i == 1 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.5f), 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kDbLbls[i]);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(3.5f) - ts.x, y - ts.y * 0.5f), C.textFaint, kDbLbls[i]);
    }
    ImGui::PopFont();

    const double fL = tone, fR = tone * 1.07;
    constexpr int kSpecN = 120;
    ImVec2 ptsL[kSpecN + 1], ptsR[kSpecN + 1];
    ImVec2 pkL{fToX(fL), dbToY(0.0)}, pkR{fToX(fR), dbToY(0.0)};
    double pkDbL = -99.0, pkDbR = -99.0;
    for (int i = 0; i <= kSpecN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kSpecN);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const float x = wp0.x + padL + static_cast<float>(u) * pw;
      const double mL = drumSvfMag(f, fL, bpRes, sr).bp;
      const double mR = drumSvfMag(f, fR, bpRes, sr).bp;
      const double dbL = 20.0 * std::log10(std::max(1e-3, mL));
      const double dbR = 20.0 * std::log10(std::max(1e-3, mR));
      ptsL[i] = ImVec2(x, dbToY(dbL));
      ptsR[i] = ImVec2(x, dbToY(dbR));
      if (dbL > pkDbL) {
        pkDbL = dbL;
        pkL = ptsL[i];
      }
      if (dbR > pkDbR) {
        pkDbR = dbR;
        pkR = ptsR[i];
      }
    }
    // Shaded stereo offset pocket between L peak and R peak
    const float xL = fToX(fL), xR = fToX(fR);
    cv.dl->AddRectFilled(ImVec2(xL, wp0.y + padT), ImVec2(std::max(xL + cv.d(3.0f), xR), yBot),
                         theme::withAlpha(A.mod, C.dark ? 0.14f : 0.12f));
    dusk::fillUnder(cv.dl, ptsR, kSpecN + 1, yBot, A.mod, C.dark ? 0.18f : 0.10f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, ptsR, kSpecN + 1, theme::withAlpha(A.mod, stereo > 0.02 ? 1.0f : 0.55f), cv.d(1.5f), C.dark);
    dusk::fillUnder(cv.dl, ptsL, kSpecN + 1, yBot, A.hot, C.dark ? 0.22f : 0.12f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, ptsL, kSpecN + 1, A.hot, cv.d(1.75f), C.dark);
    drumGlowDot(cv.dl, pkR, cv.d(2.6f), A.mod, C.wellBg, C.dark);
    drumGlowDot(cv.dl, pkL, cv.d(2.8f), A.hot, C.wellBg, C.dark);

    // Scope header captions
    char spHdr[36];
    std::snprintf(spHdr, sizeof spHdr, "%.2f / %.2f kHz", fL / 1000.0, fR / 1000.0);
    ImGui::PushFont(app().fontMonoBold, cv.font(7.8f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(4.5f)), C.textFaint, "STEREO BANDPASS BODY (L \xC2\xB7 R +7%)");
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.8f));
    const ImVec2 ssz = ui::TextSizeExact(spHdr);
    cv.dl->AddText(ImVec2(wp1.x - padR - ssz.x, wp0.y + cv.d(4.5f)), A.mod, spHdr);
    ImGui::PopFont();

    cv.dl->PopClipRect();
  }

  // ---- Bottom Row: 3 Dusk Grid Synthesis Modules (y=262..526, h=264)
  // Card 1: MULTI-TAP BURST ENGINE (x=12, w=274) — 4 params + Micro-Flam Zoom
  dusk::card(cv, 12, 262, 274, 264);
  drumTopStripe(cv, 12, 262, 274, A.hot);
  {
    char bHdr[36];
    std::snprintf(bHdr, sizeof bHdr, "%d %s \xC2\xB7 %.1f ms", hits, hits == 1 ? "HIT" : "HITS", spread * 1000.0);
    dusk::caption(cv, 24, 272, 250, "MULTI-TAP BURST ENGINE", bHdr, A.hot);
  }
  dusk::tintKnob(a, t, cv, ClapHits, 86, 292, 36, "Hits", 96, A.hot, true,
           [](double v) { return std::to_string(std::clamp(static_cast<int>(std::lround(v)), 1, 8)); }, 2);
  dusk::tintKnob(a, t, cv, ClapSpread, 212, 292, 36, "Spread", 96, A.hot, true, [](double v) { return drumFmtTime(v, true); });
  dusk::tintKnob(a, t, cv, ClapHitDecay, 86, 370, 32, "Hit Decay", 96, A.accent, false, [](double v) { return drumFmtTime(v, true); });
  dusk::tintKnob(a, t, cv, ClapFalloff, 212, 370, 32, "Hit Falloff", 96, A.rose, false, drumFmtPct);

  // Embedded Micro-Flam Zoom Scope (x=24, y=446, w=250, h=68)
  {
    const auto zoomR = dusk::well(cv, 24, 446, 250, 68);
    const ImVec2 zp0 = zoomR.first, zp1 = zoomR.second;
    const float zw = zp1.x - zp0.x, zh = zp1.y - zp0.y;
    const float padL = cv.d(9.0f), padR = cv.d(9.0f), padT = cv.d(20.0f), padB = cv.d(13.0f);
    const float pw = std::max(1.0f, zw - padL - padR), ph = std::max(12.0f, zh - padT - padB);
    const double zDur = std::max(0.056, tailStart * 1.32);
    auto tToX = [&](double sec) { return zp0.x + padL + static_cast<float>(std::clamp(sec / zDur, 0.0, 1.0)) * pw; };
    auto aToY = [&](double amp) { return zp0.y + padT + cv.d(2.0f) + (1.0f - static_cast<float>(std::clamp(amp, 0.0, 1.0))) * (ph - cv.d(2.0f)); };
    const float yBot = zp0.y + padT + ph;

    cv.dl->PushClipRect(ImVec2(zp0.x + 1.0f, zp0.y + 1.0f), ImVec2(zp1.x - 1.0f, zp1.y - 1.0f), true);

    ImGui::PushFont(app().fontMono, cv.font(7.0f));
    const double zStep = zDur <= 0.065 ? 0.015 : (zDur <= 0.13 ? 0.030 : 0.050);
    for (int i = 0; i <= 4; ++i) {
      const double tm = i * zStep;
      if (tm > zDur * 0.95) break;
      const float x = tToX(tm);
      cv.dl->AddLine(ImVec2(x, zp0.y + padT), ImVec2(x, yBot), C.gridSub, 1.0f);
      char tb[16];
      std::snprintf(tb, sizeof tb, "%.0f ms", tm * 1000.0);
      const ImVec2 ts = ui::TextSizeExact(tb);
      cv.dl->AddText(ImVec2(i == 0 ? x : x - ts.x * 0.5f, zp1.y - cv.d(10.5f)), C.textFaint, tb);
    }
    ImGui::PopFont();

    // Dashed coral-rose falloff envelope across tap peaks
    if (hits >= 2) {
      for (int b = 0; b + 1 < hits; ++b) {
        dusk::dashedLine(cv.dl, ImVec2(tToX(taps[b].tb), aToY(taps[b].amp)),
                         ImVec2(tToX(taps[b + 1].tb), aToY(taps[b + 1].amp)),
                         theme::withAlpha(A.rose, C.dark ? 0.75f : 0.85f), cv.d(2.5f), cv.d(2.0f), cv.d(1.0f));
      }
    }

    // Individual staggered bursts + humanize jitter brackets + H1L/H2R labels
    const double pulseSpan = std::min(zDur * 0.35, std::max(0.012, hitDecay * 3.5));
    for (int b = 0; b < hits; ++b) {
      const ImU32 col = (taps[b].isRight && stereo > 0.02) ? A.mod : A.hot;
      ImVec2 pPts[25];
      int pn = 0;
      for (int j = 0; j <= 24; ++j) {
        const double dt = (static_cast<double>(j) / 24.0) * pulseSpan;
        const double tm = taps[b].tb + dt;
        if (tm > zDur) break;
        pPts[pn++] = ImVec2(tToX(tm), aToY(taps[b].amp * std::exp(-dt / hitDecay)));
      }
      if (pn >= 2) {
        dusk::fillUnder(cv.dl, pPts, pn, yBot, col, C.dark ? 0.20f : 0.12f, 0.0f, zp0.y + padT);
        dusk::glowPoly(cv.dl, pPts, pn, col, cv.d(1.35f), C.dark);
      }
      if (b > 0 && humanize > 0.01) {
        const float xLo = tToX(std::max(0.0, taps[b].nom * (1.0 - 0.3 * humanize)));
        const float xHi = tToX(std::min(zDur, taps[b].nom * (1.0 + 0.3 * humanize)));
        const float yB = aToY(taps[b].amp) - cv.d(2.5f);
        cv.dl->AddLine(ImVec2(xLo, yB), ImVec2(xHi, yB), A.violet, cv.d(1.25f));
      }
      if (hits <= 5 || (b % 2 == 0) || b == hits - 1) {
        char hl[10];
        std::snprintf(hl, sizeof hl, "H%d%c", b + 1, taps[b].isRight ? 'R' : 'L');
        ImGui::PushFont(app().fontMonoBold, cv.font(6.8f));
        cv.dl->AddText(ImVec2(tToX(taps[b].tb) + cv.d(5.0f), aToY(taps[b].amp) + cv.d(0.5f)), col, hl);
        ImGui::PopFont();
      }
    }

    // Vertical tail launch gate + reverberant tail curve from tailStart
    const float xTail = tToX(tailStart);
    dusk::dashedLine(cv.dl, ImVec2(xTail, aToY(0.85)), ImVec2(xTail, yBot),
                     theme::withAlpha(A.led, C.dark ? 0.72f : 0.82f), cv.d(2.0f), cv.d(2.0f), cv.d(1.0f));
    if (tailStart < zDur) {
      ImVec2 tPts[21];
      for (int j = 0; j <= 20; ++j) {
        const double tm = tailStart + (static_cast<double>(j) / 20.0) * (zDur - tailStart);
        tPts[j] = ImVec2(tToX(tm), aToY(0.85 * std::exp(-(tm - tailStart) / (decay * 0.35))));
      }
      for (int j = 0; j < 20; j += 2) cv.dl->AddLine(tPts[j], tPts[j + 1], A.led, cv.d(1.25f));
    }

    char zL[32], zR[32];
    std::snprintf(zL, sizeof zL, "0\xE2\x80\x93%.0f ms MICRO-FLAM ZOOM", zDur * 1000.0);
    std::snprintf(zR, sizeof zR, "FALLOFF %.0f%% \xC2\xB7 HUM %.0f%%", falloff * 100.0, humanize * 100.0);
    ImGui::PushFont(app().fontMonoBold, cv.font(7.0f));
    cv.dl->AddText(ImVec2(zp0.x + cv.d(7.0f), zp0.y + cv.d(4.0f)), C.textFaint, zL);
    ImGui::PopFont();
    ImGui::PushFont(app().fontMono, cv.font(7.0f));
    const ImVec2 zrsz = ui::TextSizeExact(zR);
    cv.dl->AddText(ImVec2(zp1.x - cv.d(7.0f) - zrsz.x, zp0.y + cv.d(4.0f)), A.violet, zR);
    ImGui::PopFont();

    cv.dl->PopClipRect();
  }

  // Card 2: TAIL & BANDPASS BODY (x=294, w=248) — 3 params
  dusk::card(cv, 294, 262, 248, 264);
  drumTopStripe(cv, 294, 262, 248, A.mod);
  {
    char tbHdr[32];
    std::snprintf(tbHdr, sizeof tbHdr, "%.2f / %.2f kHz", tone / 1000.0, tone * 1.07 / 1000.0);
    dusk::caption(cv, 306, 272, 224, "TAIL & BANDPASS BODY", tbHdr, A.mod);
  }
  dusk::tintKnob(a, t, cv, ClapDecay, 362, 292, 38, "Decay", 92, A.led, true, [](double v) { return drumFmtTime(v, false); });
  dusk::tintKnob(a, t, cv, ClapTone, 474, 292, 38, "Tone", 92, A.mod, true, drumFmtHz);
  dusk::tintKnob(a, t, cv, ClapWidth, 362, 376, 34, "Width", 92, A.mod, false, drumFmtPct);
  {
    const std::string lBand = drumFmtHz(tone);
    const std::string rBand = drumFmtHz(tone * 1.07);
    dusk::readout(cv, 418, 380, 112, 22, "L Band", lBand.c_str(), normTone, A.hot);
    dusk::readout(cv, 418, 408, 112, 22, "R Band", rBand.c_str(), std::min(1.0f, normTone + 0.05f), A.mod);
  }
  dusk::rule(cv, 306, 450, 224);
  {
    char qBuf[32], onBuf[32];
    std::snprintf(qBuf, sizeof qBuf, "%.2f (Width %.0f%%)", bpRes, cWidth * 100.0);
    std::snprintf(onBuf, sizeof onBuf, "%.1f ms \xC2\xB7 0.85\xC3\x97", tailStart * 1000.0);
    dusk::readout(cv, 306, 460, 224, 22, "Bandpass Q-Res", qBuf, static_cast<float>(bpRes), A.mod);
    dusk::readout(cv, 306, 490, 224, 24, "Reverb Tail Onset", onBuf, normDecay, A.led);
  }

  // Card 3: STEREO & OUTPUT (x=550, w=238) — 4 params
  dusk::card(cv, 550, 262, 238, 264);
  drumTopStripe(cv, 550, 262, 238, A.led);
  {
    char stHdr[28];
    std::snprintf(stHdr, sizeof stHdr, "L/R FLAM \xC2\xB7 %.0f%%", stereo * 100.0);
    dusk::caption(cv, 562, 272, 214, "STEREO & OUTPUT", stHdr, A.led);
  }
  dusk::tintKnob(a, t, cv, ClapStereo, 614, 292, 36, "Stereo", 90, A.mod, true, drumFmtPct);
  dusk::tintKnob(a, t, cv, ClapHumanize, 724, 292, 36, "Humanize", 90, A.violet, false, drumFmtPct);
  dusk::tintKnob(a, t, cv, ClapPan, 614, 374, 34, "Pan", 90, A.neutral, false, drumFmtPan);
  dusk::tintKnob(a, t, cv, ClapVolume, 724, 373, 36, "Volume", 90, A.led, true, drumFmtPct);
  dusk::rule(cv, 562, 450, 214);
  {
    char decBuf[32], jitBuf[32];
    std::snprintf(decBuf, sizeof decBuf, "1.07\xC3\x97 \xC2\xB7 %.0f%% Blend", stereo * 100.0);
    std::snprintf(jitBuf, sizeof jitBuf, "\xC2\xB1%.1f%% \xC2\xB7 %.0f%% Hum", humanize * 30.0, humanize * 100.0);
    dusk::readout(cv, 562, 460, 214, 22, "R Decorrelation", decBuf, static_cast<float>(stereo), A.mod);
    dusk::readout(cv, 562, 490, 214, 24, "Timing Jitter", jitBuf, static_cast<float>(humanize), A.violet);
  }

  dusk::end(top);
}
}  // namespace hatclap
using hatclap::editorHatFl;
using hatclap::editorClapFl;

// ======================================================================= Pluck
// K-401 Batch 8 Option A — Waveguide String Lab & Harmonic Decay Stage (840 x 556).
// Theme-compliant Dusk Grid layout (zero hardcoded light-neutral literals) preserving
// all 9 real Karplus-Strong parameters (Decay, Damping, Brightness, Pick Position,
// Stereo Width, Release, Volume, Normalize Decay, Gate Damp on Release).
constexpr float kPluckW = 840.0f, kPluckH = 556.0f;

// Theme-compliant recessed telemetry status bar with bottom accent fill.
void pluckTelemetryBar(const dusk::Canvas& cv, float x, float y, float w, float h, const char* label, const char* valText,
                       float fill01, ImU32 accentCol) {
  const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
  const float r = cv.d(3.5f);
  cv.dl->AddRectFilled(p0, p1, cv.c.fieldBg, r);
  const float barH = std::max(1.5f, cv.d(2.0f));
  const float by1 = p1.y - cv.d(0.8f), by0 = by1 - barH;
  const float bx0 = p0.x + cv.d(2.0f), bx1 = p1.x - cv.d(2.0f), bw = std::max(1.0f, bx1 - bx0);
  const float f = std::clamp(fill01, 0.0f, 1.0f);
  if (f > 0.002f) {
    cv.dl->AddRectFilled(ImVec2(bx0, p0.y + 1.0f), ImVec2(bx0 + bw * f, by0 - 0.5f),
                         theme::withAlpha(accentCol, cv.c.dark ? 0.10f : 0.08f), cv.d(1.5f));
    cv.dl->AddRectFilled(ImVec2(bx0, by0), ImVec2(bx0 + bw * f, by1), theme::withAlpha(accentCol, 0.88f), cv.d(1.0f));
  }
  cv.dl->AddRect(p0, p1, cv.c.fieldBorder, r, 0, 1.0f);
  const float fsz = cv.font(9.2f);
  const float textH = std::max(4.0f, (by0 - cv.d(1.0f)) - p0.y);
  cv.dl->PushClipRect(ImVec2(p0.x + cv.d(2.0f), p0.y), ImVec2(p1.x - cv.d(2.0f), by0), true);
  if (label && *label) {
    ImGui::PushFont(nullptr, fsz);
    cv.dl->AddText(ImVec2(p0.x + cv.d(7.0f), theme::textTop(ImGui::GetFont(), fsz, p0.y, textH)), cv.c.textDim, label);
    ImGui::PopFont();
  }
  if (valText && *valText) {
    ImGui::PushFont(app().fontMono, fsz);
    const ImVec2 vsz = ui::TextSizeExact(valText);
    cv.dl->AddText(ImVec2(p1.x - cv.d(7.0f) - vsz.x, theme::textTop(ImGui::GetFont(), fsz, p0.y, textH)), cv.c.text, valText);
    ImGui::PopFont();
  }
  cv.dl->PopClipRect();
}

// UI-thread Karplus-Strong stereo preview simulation matching PluckGen (Generators.cpp),
// cached per plugin target by parameter values so idle frames do zero work.
struct PluckWaveSim {
  static constexpr int kCols = 180;
  std::array<float, PlkCount> sig{};
  bool valid = false;
  std::array<float, kCols> hiL{}, loL{}, hiR{}, loR{};
  float noteOffFrac = 0.72f;
};

const PluckWaveSim& pluckSimCache(uint64_t key, double decay, double damp, double bright, double pickPos, double width, double rel,
                                  double vol, bool norm, bool gate) {
  static std::map<uint64_t, PluckWaveSim> cache;
  PluckWaveSim& sim = cache[key];
  const std::array<float, PlkCount> cur = {static_cast<float>(decay),    static_cast<float>(damp), static_cast<float>(bright),
                                           static_cast<float>(pickPos),  static_cast<float>(width), static_cast<float>(rel),
                                           static_cast<float>(vol),      norm ? 1.0f : 0.0f,        gate ? 1.0f : 0.0f};
  if (sim.valid && sim.sig == cur) return sim;
  sim.sig = cur;
  sim.valid = true;

  constexpr int kSr = 11025;
  constexpr int kTotal = 4400;  // ~400 ms display window
  constexpr double kHz = 164.81;  // E3 reference pitch
  const int noteOffAt = static_cast<int>(kTotal * 0.72);
  sim.noteOffFrac = static_cast<float>(noteOffAt) / static_cast<float>(kTotal);

  const double g = std::pow(10.0, -3.0 / (std::max(0.05, decay) * (norm ? kHz : 220.0)));
  const double relMul = std::exp(-1.0 / std::max(1.0, rel * static_cast<double>(kSr) * 0.25));

  std::array<float, kTotal> outL{}, outR{};
  uint32_t seed = 13374209u;
  auto nextRnd = [&]() -> double {
    seed = seed * 1664525u + 1013904223u;
    return static_cast<double>(seed) / 2147483648.0 - 1.0;
  };
  constexpr int kMaxBuf = 128;
  std::array<float, kMaxBuf> buf{}, ex{};
  const double a = 1.0 - 0.9 * (1.0 - bright);
  for (int ch = 0; ch < 2; ++ch) {
    const double chHz = kHz * std::pow(2.0, (ch ? 1.0 : -1.0) * width * 4.0 / 1200.0);
    const int len = std::clamp(static_cast<int>(std::lround(static_cast<double>(kSr) / chHz)), 8, kMaxBuf - 1);
    double lp = 0.0;
    for (int i = 0; i < len; ++i) {
      lp += (nextRnd() - lp) * a;
      ex[static_cast<size_t>(i)] = static_cast<float>(lp);
    }
    const int p = std::clamp(static_cast<int>(std::lround(pickPos * static_cast<double>(len))), 1, len - 1);
    float maxA = 1e-4f;
    for (int i = 0; i < len; ++i) {
      const float v = ex[static_cast<size_t>(i)] - (i >= p ? ex[static_cast<size_t>(i - p)] : 0.0f);
      buf[static_cast<size_t>(i)] = v;
      maxA = std::max(maxA, std::fabs(v));
    }
    for (int i = 0; i < len; ++i) buf[static_cast<size_t>(i)] /= maxA;
    int pos = 0;
    double amp = 1.0;
    auto& dst = (ch == 0) ? outL : outR;
    for (int i = 0; i < kTotal; ++i) {
      const int i0 = pos % len;
      const int i1 = (i0 + 1) % len;
      const double x0 = buf[static_cast<size_t>(i0)];
      const double x1 = buf[static_cast<size_t>(i1)];
      buf[static_cast<size_t>(i0)] = static_cast<float>(((1.0 - damp) * x0 + damp * 0.5 * (x0 + x1)) * g);
      if (gate && i >= noteOffAt) amp *= relMul;
      dst[static_cast<size_t>(i)] = static_cast<float>(x0 * amp * vol);
      pos = i1;
    }
  }

  for (int c = 0; c < PluckWaveSim::kCols; ++c) {
    const int i0 = (c * kTotal) / PluckWaveSim::kCols;
    const int i1 = std::min(kTotal, std::max(i0 + 1, ((c + 1) * kTotal) / PluckWaveSim::kCols));
    float mnL = 0.0f, mxL = 0.0f, mnR = 0.0f, mxR = 0.0f;
    for (int i = i0; i < i1; ++i) {
      mnL = std::min(mnL, outL[static_cast<size_t>(i)]);
      mxL = std::max(mxL, outL[static_cast<size_t>(i)]);
      mnR = std::min(mnR, outR[static_cast<size_t>(i)]);
      mxR = std::max(mxR, outR[static_cast<size_t>(i)]);
    }
    sim.hiL[static_cast<size_t>(c)] = mxL;
    sim.loL[static_cast<size_t>(c)] = mnL;
    sim.hiR[static_cast<size_t>(c)] = mxR;
    sim.loR[static_cast<size_t>(c)] = mnR;
  }
  return sim;
}

// Exact comb pick + 1-pole brightness LP + 2-tap KS damping transfer magnitude (dB) at time tSec.
double pluckHarmonicDb(double k, double tSec, double f0, double decay, double damp, double bright, double pickPos, bool norm) {
  constexpr double kSr = 44100.0;
  constexpr double kPi = 3.14159265358979323846;
  const double comb = std::fabs(std::sin(kPi * k * pickPos));
  const double a = 1.0 - 0.9 * (1.0 - bright);
  const double w = 2.0 * kPi * k * f0 / kSr;
  const double lpMag = a / std::hypot(1.0 - (1.0 - a) * std::cos(w), (1.0 - a) * std::sin(w));
  const double g = std::pow(10.0, -3.0 / (std::max(0.05, decay) * (norm ? f0 : 220.0)));
  const double d2 = damp * 0.5;
  const double hPass = g * std::hypot((1.0 - d2) + d2 * std::cos(w), -d2 * std::sin(w));
  const double mag = std::max(1e-5, comb * lpMag * std::pow(std::clamp(hPass, 1e-6, 1.0), f0 * tSec));
  return 20.0 * std::log10(mag);
}

// Fills a closed ribbon polygon between upper and lower point arrays (length N).
void fillEnvelopeBand(ImDrawList* dl, const ImVec2* hi, const ImVec2* lo, int n, ImU32 col) {
  if (n < 2) return;
  const ImVec2 uv = dl->_Data->TexUvWhitePixel;
  dl->PrimReserve((n - 1) * 6, (n - 1) * 4);
  for (int i = 0; i < n - 1; ++i) {
    const ImDrawIdx idx = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(hi[i], uv, col);
    dl->PrimWriteVtx(hi[i + 1], uv, col);
    dl->PrimWriteVtx(lo[i + 1], uv, col);
    dl->PrimWriteVtx(lo[i], uv, col);
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 1));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(idx);
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 2));
    dl->PrimWriteIdx(static_cast<ImDrawIdx>(idx + 3));
  }
}

void editorPluckFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, kPluckW, kPluckH, 42);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 violet = theme::litRole(theme::role::kLfo[0]);
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);

  // Live parameter snapshot (9 / 9 real parameters)
  const double decay = std::clamp(static_cast<double>(val(st, PlkDecay, 2.5f)), 0.1, 20.0);
  const double damp = std::clamp(static_cast<double>(val(st, PlkDamping, 0.35f)), 0.0, 1.0);
  const double bright = std::clamp(static_cast<double>(val(st, PlkBrightness, 0.70f)), 0.0, 1.0);
  const double pickPos = std::clamp(static_cast<double>(val(st, PlkPosition, 0.18f)), 0.02, 0.50);
  const double stereoW = std::clamp(static_cast<double>(val(st, PlkWidth, 0.50f)), 0.0, 1.0);
  const double relSec = std::clamp(static_cast<double>(val(st, PlkRelease, 0.08f)), 0.005, 2.0);
  const double vol = std::clamp(static_cast<double>(val(st, PlkVolume, 0.80f)), 0.0, 1.0);
  const bool norm = bval(st, PlkNormalize, true);
  const bool gate = bval(st, PlkGate, true);
  const double detuneCt = stereoW * 4.0;
  const double nullFreq = 1.0 / std::max(0.02, pickPos);

  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  auto fmtTime = [](double v) {
    char b[20];
    if (v < 0.995) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
    else std::snprintf(b, sizeof b, "%.2f s", v);
    return std::string(b);
  };

  // ---- Top Utility Bar (y=8, h=34)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) dusk::card(cv, 12, 8, 816, 34);
  if (b2ed::items(t)) {
  dusk::tintToggle(a, t, cv, PlkNormalize, 248, 14, 146, 22, "Normalize Decay", C.led, 9.6f, dusk::TintOpts().salt(1000).dev(false));
  dusk::tintToggle(a, t, cv, PlkGate, 402, 14, 146, 22, "Gate on Release", C.hot, 9.6f, dusk::TintOpts().salt(1000).dev(false));
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 176);  // (the voice count and meters next to the switches on the header row)
  dusk::caption(cv, 650, 20, 138, "", "16 VOICES", C.textDim);
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 798, 15, 6, 20, outDb, false, 48.0f);
  dusk::meterBar(cv, 807, 15, 6, 20, outDb - (stereoW > 0.05 ? 0.6f : 0.0f), false, 48.0f);
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Visualiser Row (y=50, h=212)
  // 1. Left Card: Interactive String Pick-Geometry Waveguide + Stereo KS Waveform
  dusk::card(cv, 12, 50, 470, 212);
  {
    char capR[48];
    std::snprintf(capR, sizeof capR, "PICK %.0f%% \xC2\xB7 \xC2\xB1%.1f ct", pickPos * 100.0, detuneCt);
    dusk::caption(cv, 22, 58, 450, "STRING EXCITATION & STEREO WAVEGUIDE", capR, C.hot);
  }
  {
    auto [wp0, wp1] = dusk::well(cv, 22, 74, 450, 178);
    const float ww = wp1.x - wp0.x;
    const float strH = cv.d(50.0f);
    const float xL = wp0.x + cv.d(18.0f), xR = wp1.x - cv.d(18.0f), strW = std::max(1.0f, xR - xL);
    const float strCy = wp0.y + strH * 0.56f;

    // String tension bed (subtle deeper tone) + horizontal divider
    const ImU32 bedCol = C.dark ? theme::mix(C.wellBg, P.ink, 0.24f) : theme::mix(C.wellBg, P.surface800, 0.35f);
    cv.dl->AddRectFilled(ImVec2(wp0.x + 1.0f, wp0.y + 1.0f), ImVec2(wp1.x - 1.0f, wp0.y + strH), bedCol, cv.d(3.0f),
                         ImDrawFlags_RoundCornersTop);
    cv.dl->AddLine(ImVec2(wp0.x + 1.0f, wp0.y + strH), ImVec2(wp1.x - 1.0f, wp0.y + strH), C.wellBorder, 1.0f);

    // Standing wave ghost envelopes + vibrating string geometry
    constexpr int kStrN = 64;
    ImVec2 envUp[kStrN + 1], envDn[kStrN + 1], strPts[kStrN + 1];
    constexpr float kPiF = 3.14159265f;
    const float pF = static_cast<float>(pickPos);
    const float brF = static_cast<float>(bright);
    for (int i = 0; i <= kStrN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kStrN);
      const float px = xL + u * strW;
      const float tri = u <= pF ? (u / std::max(0.02f, pF)) : ((1.0f - u) / std::max(0.02f, 1.0f - pF));
      const float amp = strH * 0.25f * (0.62f * std::sin(kPiF * u) + 0.38f * tri);
      envUp[i] = ImVec2(px, strCy - amp);
      envDn[i] = ImVec2(px, strCy + amp);
      const float vib = std::sin(kPiF * u) * 0.55f + std::sin(2.0f * kPiF * u) * (0.16f + 0.16f * brF) +
                        std::sin(3.0f * kPiF * u) * (0.06f + 0.12f * brF);
      strPts[i] = ImVec2(px, strCy - strH * 0.22f * vib);
    }
    fillEnvelopeBand(cv.dl, envUp, envDn, kStrN + 1, theme::withAlpha(C.hot, C.dark ? 0.10f : 0.12f));
    cv.dl->AddPolyline(envUp, kStrN + 1, theme::withAlpha(C.hot, 0.38f), 0, cv.d(1.0f));
    cv.dl->AddPolyline(envDn, kStrN + 1, theme::withAlpha(C.mod, 0.34f), 0, cv.d(1.0f));
    cv.dl->AddLine(ImVec2(xL, strCy), ImVec2(xR, strCy), C.gridLine, 1.0f);
    dusk::glowPoly(cv.dl, strPts, kStrN + 1, C.hot, cv.d(1.5f), C.dark);

    // Bridge (0%) & Nut (100%) posts + labels
    const ImU32 postCol = C.dark ? C.textDim : C.text;
    cv.dl->AddRectFilled(ImVec2(xL - cv.d(3.0f), strCy - cv.d(8.0f)), ImVec2(xL + cv.d(1.0f), strCy + cv.d(8.0f)), postCol, cv.d(1.0f));
    cv.dl->AddRectFilled(ImVec2(xR - cv.d(1.0f), strCy - cv.d(8.0f)), ImVec2(xR + cv.d(3.0f), strCy + cv.d(8.0f)), postCol, cv.d(1.0f));
    ImGui::PushFont(a.fontMono, cv.font(7.6f));
    const float strLblY = wp0.y + strH - cv.d(10.5f);
    cv.dl->AddText(ImVec2(xL, strLblY), C.textFaint, "BRIDGE 0%");
    const ImVec2 nutSz = ui::TextSizeExact("NUT 100%");
    cv.dl->AddText(ImVec2(xR - nutSz.x, strLblY), C.textFaint, "NUT 100%");
    ImGui::PopFont();

    // Interactive Pick Position drag zone over the string bed
    ImGui::SetCursorScreenPos(ImVec2(wp0.x, wp0.y));
    ImGui::InvisibleButton("##plk_pick_drag", ImVec2(ww, strH));
    const bool pickHov = ImGui::IsItemHovered();
    const bool pickAct = ImGui::IsItemActive();
    if (pickAct && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
      const float u = (ImGui::GetIO().MousePos.x - xL) / strW;
      const double newPos = std::clamp(static_cast<double>(u), 0.02, 0.50);
      a.doc.setParam(t.pid(PlkPosition), newPos, true);
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    if (pickHov) a.setHint("Pick position · drag horizontally along the string (2%..50%) to shift comb nulls");

    // Pick vertical dashed guide + glowing diamond handle
    const float pickX = xL + pF * strW;
    dusk::dashedLine(cv.dl, ImVec2(pickX, wp0.y + cv.d(4.0f)), ImVec2(pickX, wp0.y + strH - cv.d(2.0f)),
                     theme::withAlpha(C.hot, 0.72f), cv.d(2.0f), cv.d(2.0f), 1.0f);
    const float dr = cv.d(pickAct || pickHov ? 6.2f : 5.4f);
    ImVec2 dia[4] = {ImVec2(pickX, strCy - dr), ImVec2(pickX + dr * 0.86f, strCy), ImVec2(pickX, strCy + dr),
                     ImVec2(pickX - dr * 0.86f, strCy)};
    if (C.dark && (pickHov || pickAct)) cv.dl->AddCircleFilled(ImVec2(pickX, strCy), dr * 1.9f, theme::withAlpha(C.hot, 0.20f), 16);
    cv.dl->AddConvexPolyFilled(dia, 4, C.wellBg);
    cv.dl->AddPolyline(dia, 4, C.hot, ImDrawFlags_Closed, cv.d(1.7f));

    // Top-right PICK pill (cleanly clear of standing wave)
    {
      char pb[24];
      std::snprintf(pb, sizeof pb, "PICK %.0f%%", pickPos * 100.0);
      const ImVec2 b0(xR - cv.d(66.0f), wp0.y + cv.d(3.5f)), b1(xR, wp0.y + cv.d(16.0f));
      cv.dl->AddRectFilled(b0, b1, theme::withAlpha(C.fieldBg, 0.92f), cv.d(2.5f));
      cv.dl->AddRect(b0, b1, theme::withAlpha(C.hot, 0.56f), cv.d(2.5f), 0, 1.0f);
      ImGui::PushFont(a.fontMonoBold, cv.font(7.6f));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(7.6f), b0, b1, C.hot, pb);
      ImGui::PopFont();
    }

    // Lower Simulated Stereo Karplus-Strong Waveform Zone (with dedicated 15px legend lane)
    const float wLegY = wp0.y + strH + cv.d(3.0f);
    const float wTop = wp0.y + strH + cv.d(17.0f);
    const float wBot = wp1.y - cv.d(16.0f);
    const float wH = std::max(8.0f, wBot - wTop);
    const float wCy = wTop + wH * 0.5f;

    for (int i = 1; i < 4; ++i) {
      const float gx = xL + strW * (static_cast<float>(i) / 4.0f);
      cv.dl->AddLine(ImVec2(gx, wTop - cv.d(2.0f)), ImVec2(gx, wBot), C.gridSub, 1.0f);
    }
    dusk::dashedLine(cv.dl, ImVec2(xL, wCy), ImVec2(xR, wCy), C.gridLine, cv.d(2.0f), cv.d(3.0f), 1.0f);

    const PluckWaveSim& sim = pluckSimCache(t.key(), decay, damp, bright, pickPos, stereoW, relSec, vol, norm, gate);
    const float offX = xL + sim.noteOffFrac * strW;
    if (gate) {
      cv.dl->AddRectFilled(ImVec2(offX, wTop - cv.d(2.0f)), ImVec2(xR, wBot), theme::withAlpha(rose, C.dark ? 0.08f : 0.10f));
      dusk::dashedLine(cv.dl, ImVec2(offX, wp0.y + strH + cv.d(2.0f)), ImVec2(offX, wBot), rose, cv.d(3.0f), cv.d(2.5f), cv.d(1.1f));
      ImGui::PushFont(a.fontMonoBold, cv.font(7.5f));
      const ImVec2 ns = ui::TextSizeExact("NOTE OFF");
      cv.dl->AddText(ImVec2(offX - cv.d(5.0f) - ns.x, wLegY), rose, "NOTE OFF");
      ImGui::PopFont();
      ImGui::PushFont(a.fontMono, cv.font(7.5f));
      const std::string rLbl = "REL " + fmtTime(relSec);
      cv.dl->AddText(ImVec2(offX + cv.d(5.0f), wLegY), C.textDim, rLbl.c_str());
      ImGui::PopFont();
    } else {
      ImGui::PushFont(a.fontMono, cv.font(7.5f));
      const ImVec2 frSz = ui::TextSizeExact("GATE OFF \xC2\xB7 FREE RING");
      cv.dl->AddText(ImVec2(xR - frSz.x, wLegY), C.textFaint, "GATE OFF \xC2\xB7 FREE RING");
      ImGui::PopFont();
    }

    // Stereo waveform envelopes (R cyan behind, L amber front)
    ImVec2 pHiL[PluckWaveSim::kCols], pLoL[PluckWaveSim::kCols];
    ImVec2 pHiR[PluckWaveSim::kCols], pLoR[PluckWaveSim::kCols];
    const float sc = wH * 0.45f;
    for (int c = 0; c < PluckWaveSim::kCols; ++c) {
      const float px = xL + (static_cast<float>(c) / static_cast<float>(PluckWaveSim::kCols - 1)) * strW;
      pHiL[c] = ImVec2(px, wCy - sim.hiL[static_cast<size_t>(c)] * sc);
      pLoL[c] = ImVec2(px, wCy - sim.loL[static_cast<size_t>(c)] * sc);
      pHiR[c] = ImVec2(px, wCy - sim.hiR[static_cast<size_t>(c)] * sc * 0.92f);
      pLoR[c] = ImVec2(px, wCy - sim.loR[static_cast<size_t>(c)] * sc * 0.92f);
    }
    fillEnvelopeBand(cv.dl, pHiR, pLoR, PluckWaveSim::kCols, theme::withAlpha(C.mod, C.dark ? 0.20f : 0.22f));
    fillEnvelopeBand(cv.dl, pHiL, pLoL, PluckWaveSim::kCols, theme::withAlpha(C.hot, C.dark ? 0.28f : 0.26f));
    cv.dl->AddPolyline(pHiR, PluckWaveSim::kCols, theme::withAlpha(C.mod, 0.78f), 0, cv.d(1.0f));
    cv.dl->AddPolyline(pHiL, PluckWaveSim::kCols, C.hot, 0, cv.d(1.25f));
    cv.dl->AddPolyline(pLoL, PluckWaveSim::kCols, theme::withAlpha(C.hot, 0.72f), 0, cv.d(1.0f));

    // Left waveform legend & bottom time axis
    ImGui::PushFont(a.fontMono, cv.font(7.5f));
    char wLeg[48];
    std::snprintf(wLeg, sizeof wLeg, "L AMBER \xC2\xB7 R CYAN (\xC2\xB1%.1f ct)", detuneCt);
    cv.dl->AddText(ImVec2(xL, wLegY), C.textDim, wLeg);
    static const char* kTimes[5] = {"0 ms", "100 ms", "200 ms", "300 ms", "400 ms"};
    const float tY = wp1.y - cv.d(11.5f);
    for (int i = 0; i < 5; ++i) {
      const float tx = xL + strW * (static_cast<float>(i) / 4.0f);
      const ImVec2 ts = ui::TextSizeExact(kTimes[i]);
      const float ax = i == 0 ? tx : i == 4 ? tx - ts.x : tx - ts.x * 0.5f;
      cv.dl->AddText(ImVec2(ax, tY), C.textFaint, kTimes[i]);
    }
    ImGui::PopFont();
  }

  // 2. Right Card: 1f-24f Layered Harmonic Damping Decay Spectrum
  dusk::card(cv, 492, 50, 336, 212);
  {
    char capR[40];
    std::snprintf(capR, sizeof capR, "COMB %.1ff \xC2\xB7 1f\xE2\x80\x93" "24f", nullFreq);
    dusk::caption(cv, 502, 58, 316, "HARMONIC DAMPING SPECTRUM", capR, C.mod);
  }
  {
    auto [hp0, hp1] = dusk::well(cv, 502, 74, 316, 178);
    const float padL = cv.d(26.0f), padR = cv.d(10.0f), padT = cv.d(24.0f), padB = cv.d(17.0f);
    const float gx0 = hp0.x + padL, gy0 = hp0.y + padT;
    const float gw = std::max(1.0f, (hp1.x - hp0.x) - padL - padR);
    const float gh = std::max(1.0f, (hp1.y - hp0.y) - padT - padB);
    const float gBot = gy0 + gh;
    constexpr double kF0 = 164.81;

    // dB grid (-48..0 dB)
    ImGui::PushFont(a.fontMono, cv.font(7.4f));
    for (int db : {0, -12, -24, -36, -48}) {
      const float gy = gy0 + (static_cast<float>(-db) / 48.0f) * gh;
      cv.dl->AddLine(ImVec2(gx0, gy), ImVec2(gx0 + gw, gy), db == 0 ? C.gridLine : C.gridSub, 1.0f);
      char dbLbl[8];
      std::snprintf(dbLbl, sizeof dbLbl, "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbLbl);
      cv.dl->AddText(ImVec2(gx0 - cv.d(4.0f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbLbl);
    }
    ImGui::PopFont();

    // Comb envelope dashed reference curve (t=0)
    constexpr int kCombN = 72;
    ImVec2 cPts[kCombN + 1];
    for (int i = 0; i <= kCombN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kCombN);
      const double k = 1.0 + u * 23.0;
      const double db = std::clamp(pluckHarmonicDb(k, 0.0, kF0, decay, damp, bright, pickPos, norm), -48.0, 0.0);
      cPts[i] = ImVec2(gx0 + static_cast<float>(u) * gw, gy0 + static_cast<float>(-db / 48.0) * gh);
    }
    cv.dl->AddPolyline(cPts, kCombN + 1, theme::withAlpha(C.hot, 0.42f), 0, cv.d(1.0f));

    // Layered harmonic decay stems (k = 1..24 at t = 0 ms amber, 140 ms cyan, 450 ms violet)
    constexpr int kHarms = 24;
    const float bw = std::max(cv.d(2.6f), (gw / static_cast<float>(kHarms)) * 0.58f);
    for (int k = 1; k <= kHarms; ++k) {
      const float cx = gx0 + ((static_cast<float>(k) - 0.5f) / static_cast<float>(kHarms)) * gw;
      const double db0 = std::clamp(pluckHarmonicDb(k, 0.0, kF0, decay, damp, bright, pickPos, norm), -48.0, 0.0);
      const double db1 = std::clamp(pluckHarmonicDb(k, 0.14, kF0, decay, damp, bright, pickPos, norm), -48.0, 0.0);
      const double db2 = std::clamp(pluckHarmonicDb(k, 0.45, kF0, decay, damp, bright, pickPos, norm), -48.0, 0.0);
      const float y0 = gy0 + static_cast<float>(-db0 / 48.0) * gh;
      const float y1 = gy0 + static_cast<float>(-db1 / 48.0) * gh;
      const float y2 = gy0 + static_cast<float>(-db2 / 48.0) * gh;
      if (gBot - y0 > 1.0f)
        cv.dl->AddRectFilled(ImVec2(cx - bw * 0.5f, y0), ImVec2(cx + bw * 0.5f, gBot), theme::withAlpha(C.hot, C.dark ? 0.34f : 0.38f), cv.d(1.0f));
      if (gBot - y1 > 1.0f)
        cv.dl->AddRectFilled(ImVec2(cx - bw * 0.5f, y1), ImVec2(cx + bw * 0.5f, gBot), theme::withAlpha(C.mod, C.dark ? 0.56f : 0.60f), cv.d(1.0f));
      if (gBot - y2 > 1.0f)
        cv.dl->AddRectFilled(ImVec2(cx - bw * 0.5f, y2), ImVec2(cx + bw * 0.5f, gBot), theme::withAlpha(violet, C.dark ? 0.85f : 0.82f), cv.d(1.0f));
      if (db0 > -44.0)
        cv.dl->AddRectFilled(ImVec2(cx - bw * 0.5f, y0), ImVec2(cx + bw * 0.5f, y0 + cv.d(1.6f)), C.hot);
    }

    // Comb-null vertical dotted marker when within 1f..24f
    if (nullFreq >= 1.0 && nullFreq <= 24.0) {
      const float nullX = gx0 + ((static_cast<float>(nullFreq) - 0.5f) / static_cast<float>(kHarms)) * gw;
      dusk::dashedLine(cv.dl, ImVec2(nullX, gy0 + cv.d(2.0f)), ImVec2(nullX, gBot), theme::withAlpha(C.hot, 0.55f), cv.d(2.0f), cv.d(2.5f), 1.0f);
    }

    // Top legend strip inside well
    ImGui::PushFont(a.fontMonoBold, cv.font(7.6f));
    const float ly = hp0.y + cv.d(5.0f);
    cv.dl->AddText(ImVec2(gx0 + cv.d(2.0f), ly), C.hot, "0 ms");
    cv.dl->AddText(ImVec2(gx0 + cv.d(38.0f), ly), C.mod, "140 ms");
    cv.dl->AddText(ImVec2(gx0 + cv.d(84.0f), ly), violet, "450 ms");
    char nl[24];
    std::snprintf(nl, sizeof nl, "NOTCH %.1ff", nullFreq);
    const ImVec2 nls = ui::TextSizeExact(nl);
    cv.dl->AddText(ImVec2(gx0 + gw - nls.x, ly), C.textDim, nl);
    ImGui::PopFont();

    // Bottom harmonic axis ticks
    ImGui::PushFont(a.fontMono, cv.font(7.5f));
    const float by = hp1.y - cv.d(11.5f);
    for (int k : {1, 6, 12, 18, 24}) {
      char kl[8];
      std::snprintf(kl, sizeof kl, "%df", k);
      const float tx = gx0 + ((static_cast<float>(k) - 0.5f) / static_cast<float>(kHarms)) * gw;
      const ImVec2 ts = ui::TextSizeExact(kl);
      cv.dl->AddText(ImVec2(tx - ts.x * 0.5f, by), C.textFaint, kl);
    }
    ImGui::PopFont();
  }

  // ---- Middle 3 Physical-Modeling Dusk Grid Cards (y=272, h=172)
  // Card 1: Excitation & Pick (Brightness, Pick Position + Comb Notch telemetry)
  dusk::stripeCard(cv, 12, 272, 264, 172, C.hot);
  dusk::caption(cv, 22, 282, 244, "EXCITATION & PICK", "NOISE LP \xC2\xB7 COMB", C.hot);
  dusk::knob(a, t, cv, PlkBrightness, 80, 308, 46, "Brightness", 104, C.hot, true, fmtPct);
  dusk::knob(a, t, cv, PlkPosition, 204, 308, 46, "Pick Position", 104, C.hot, false, fmtPct);
  {
    char combStr[32];
    std::snprintf(combStr, sizeof combStr, "%.2ff \xC2\xB7 %.1ff", nullFreq, nullFreq * 2.0);
    const float fillPos = static_cast<float>((pickPos - 0.02) / 0.48);
    pluckTelemetryBar(cv, 22, 408, 244, 24, "Comb Notch Interval", combStr, fillPos, C.hot);
  }

  // Card 2: String Resonator (Decay, Damping, Normalize Decay)
  dusk::stripeCard(cv, 286, 272, 268, 172, C.mod);
  dusk::caption(cv, 296, 282, 248, "STRING RESONATOR", "2-TAP LOOP", C.mod);
  dusk::knob(a, t, cv, PlkDecay, 356, 308, 46, "Decay", 104, C.mod, false, fmtTime);
  dusk::knob(a, t, cv, PlkDamping, 484, 308, 46, "Damping", 104, violet, false, fmtPct);
  dusk::tintToggle(a, t, cv, PlkNormalize, 298, 408, 244, 24, "Normalize Decay (Constant RT60)", C.led, 9.6f);

  // Card 3: Stereo, Gate & Output (Stereo Width, Release, Volume, Gate)
  dusk::stripeCard(cv, 564, 272, 264, 172, C.led);
  {
    char wCap[24];
    std::snprintf(wCap, sizeof wCap, "\xC2\xB1%.1f ct L/R", detuneCt);
    dusk::caption(cv, 574, 282, 244, "STEREO, GATE & OUTPUT", wCap, C.led);
  }
  dusk::knob(a, t, cv, PlkWidth, 612, 312, 40, "Stereo Width", 80, C.mod, false, fmtPct);
  dusk::knob(a, t, cv, PlkRelease, 696, 312, 40, "Release", 78, rose, false, fmtTime);
  dusk::knob(a, t, cv, PlkVolume, 780, 312, 40, "Volume", 78, C.led, false, fmtPct);
  dusk::tintToggle(a, t, cv, PlkGate, 576, 408, 240, 24, "Gate (Damp on Release)", C.hot, 9.6f);

  // ---- Bottom: Playable 4-Octave Strum Audition Keyboard (C2-C6, y=454, h=92)
  dusk::card(cv, 12, 454, 816, 92);
  {
    const keylight::ChannelLights* chLit = t.isChannel() ? keylight::lights(a, t.owner) : nullptr;
    std::string activeNotes;
    int shown = 0;
    if (chLit) {
      for (int n = 36; n <= 84 && shown < 5; ++n) {
        if (chLit->key(n) > 0.02f) {
          if (!activeNotes.empty()) activeNotes += " \xC2\xB7 ";
          activeNotes += ed::noteName(n);
          ++shown;
        }
      }
    }
    char rCap[64];
    if (!activeNotes.empty()) {
      std::snprintf(rCap, sizeof rCap, "%s \xC2\xB7 %s %s", activeNotes.c_str(), norm ? "NORMALIZED" : "1/f", fmtTime(decay).c_str());
    } else {
      std::snprintf(rCap, sizeof rCap, "STRUM TO AUDITION \xC2\xB7 %s %s", norm ? "NORMALIZED" : "NATURAL 1/f", fmtTime(decay).c_str());
    }
    dusk::caption(cv, 22, 462, 796, "AUDITION KEYBOARD (C2\xE2\x80\x93" "C6) \xC2\xB7 PLAYABLE STRUM", rCap,
                  activeNotes.empty() ? C.textDim : C.hot);

    // Subtle amber -> lime -> cyan top accent bar above the keybed
    const ImVec2 gp0 = cv.p(22, 476), gp1 = cv.p(818, 479);
    const float gmid = (gp0.x + gp1.x) * 0.5f;
    const ImU32 gL = theme::withAlpha(C.hot, C.dark ? 0.65f : 0.72f);
    const ImU32 gM = theme::withAlpha(C.led, C.dark ? 0.65f : 0.72f);
    const ImU32 gR = theme::withAlpha(C.mod, C.dark ? 0.65f : 0.72f);
    cv.dl->AddRectFilledMultiColor(gp0, ImVec2(gmid, gp1.y), gL, gM, gM, gL);
    cv.dl->AddRectFilledMultiColor(ImVec2(gmid, gp0.y), gp1, gM, gR, gR, gM);

    // 4-octave keyboard: C2 (36) .. C6 (84) = 29 white keys
    constexpr int kLowNote = 36;
    constexpr int kWhites = 29;
    static constexpr int kWOff[7] = {0, 2, 4, 5, 7, 9, 11};
    static constexpr bool kBAfter[7] = {true, true, false, true, true, true, false};
    auto whiteNote = [](int wi) { return kLowNote + (wi / 7) * 12 + kWOff[wi % 7]; };

    const ImVec2 kp0 = cv.p(22, 481), kp1 = cv.p(818, 537);
    const float kw = kp1.x - kp0.x, kh = kp1.y - kp0.y;
    const float ww = kw / static_cast<float>(kWhites);
    const float bw = ww * 0.62f, bh = kh * 0.58f;

    ImGui::SetCursorScreenPos(kp0);
    ImGui::PushID("pluck_kbd");
    ImGui::InvisibleButton("##pluck_kbd", ImVec2(kw, kh));
    const bool hov = ImGui::IsItemHovered();
    const bool act = ImGui::IsItemActive();
    const ImVec2 mp = ImGui::GetIO().MousePos;
    int hoverNote = -1;
    float clickVel = 0.85f;
    if (hov) {
      clickVel = std::clamp(0.35f + 0.65f * ((mp.y - kp0.y) / std::max(1.0f, kh)), 0.25f, 1.0f);
      for (int i = 0; i < kWhites && hoverNote < 0; ++i) {
        if (kBAfter[i % 7] && i + 1 < kWhites) {
          const float bx = kp0.x + static_cast<float>(i + 1) * ww - bw * 0.5f;
          if (mp.x >= bx && mp.x < bx + bw && mp.y < kp0.y + bh) hoverNote = whiteNote(i) + 1;
        }
      }
      if (hoverNote < 0) hoverNote = whiteNote(std::clamp(static_cast<int>((mp.x - kp0.x) / ww), 0, kWhites - 1));
    }
    static keyglide::Held pluckHeld;
    const int playing = keyglide::followItem(a, t.isChannel() ? t.owner : kNoId, hoverNote, pluckHeld, clickVel);
    keyglide::devNote("pluck", kp0, kp1, kLowNote, kWhites, playing);

    // Theme-compliant Dusk Grid piano keys (zero light-neutral literals)
    const ImU32 kWhiteTop = C.dark ? theme::mix(P.surface800, P.surface700, 0.55f) : theme::mix(P.surface800, P.paper, 0.78f);
    const ImU32 kWhiteBot = C.dark ? theme::mix(P.surface900, P.surface800, 0.62f) : theme::mix(P.surface800, P.paper, 0.52f);
    const ImU32 kBlackTop = C.dark ? P.surface950 : theme::mix(P.surface600, P.ink, 0.70f);
    const ImU32 kBlackBot = C.dark ? P.field : theme::mix(P.surface600, P.ink, 0.85f);
    cv.dl->AddRectFilled(kp0, kp1, C.wellBg, cv.d(3.0f));

    for (int i = 0; i < kWhites; ++i) {
      const int note = whiteNote(i);
      const float x0 = kp0.x + static_cast<float>(i) * ww;
      const ImVec2 a0(x0 + 0.8f, kp0.y + 0.5f), a1(x0 + ww - 0.8f, kp1.y - 0.5f);
      const float litAmt = (act && note == playing) ? 1.0f : chLit ? chLit->key(note) : 0.0f;
      const bool isLit = litAmt > 0.02f;
      if (isLit) {
        dusk::vgradRect(cv.dl, a0, a1, theme::mix(kWhiteTop, C.hot, 0.34f * litAmt), theme::mix(kWhiteBot, C.hot, 0.50f * litAmt), cv.d(2.0f));
        cv.dl->AddRect(a0, a1, theme::withAlpha(C.hot, 0.85f * litAmt), cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 1.3f);
        dusk::glowDot(cv.dl, ImVec2((a0.x + a1.x) * 0.5f, a1.y - cv.d(8.5f)), cv.d(2.5f), C.hot, C.dark);
      } else {
        const ImU32 wt = (note == hoverNote) ? theme::mix(kWhiteTop, C.hot, 0.14f) : kWhiteTop;
        const ImU32 wb = (note == hoverNote) ? theme::mix(kWhiteBot, C.hot, 0.10f) : kWhiteBot;
        dusk::vgradRect(cv.dl, a0, a1, wt, wb, cv.d(2.0f));
        cv.dl->AddRect(a0, a1, C.wellBorder, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 0.8f);
      }
      if (note % 12 == 0) {
        char oc[16];
        std::snprintf(oc, sizeof oc, "C%d", note / 12 - 1);
        ImGui::PushFont(a.fontMono, cv.font(7.8f));
        cv.dl->AddText(ImVec2(a0.x + cv.d(3.0f), a1.y - cv.d(11.0f)), isLit ? C.hot : C.textFaint, oc);
        ImGui::PopFont();
      }
    }
    for (int i = 0; i + 1 < kWhites; ++i) {
      if (!kBAfter[i % 7]) continue;
      const int note = whiteNote(i) + 1;
      const float bx = kp0.x + static_cast<float>(i + 1) * ww - bw * 0.5f;
      const ImVec2 b0(bx, kp0.y + 0.5f), b1(bx + bw, kp0.y + bh);
      const float litAmt = (act && note == playing) ? 1.0f : chLit ? chLit->key(note) : 0.0f;
      const bool isLit = litAmt > 0.02f;
      if (isLit) {
        dusk::vgradRect(cv.dl, b0, b1, theme::mix(kBlackTop, C.hot, 0.55f * litAmt), theme::mix(kBlackBot, C.hot, 0.72f * litAmt), cv.d(2.0f));
        cv.dl->AddRect(b0, b1, C.hot, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 1.2f);
        dusk::glowDot(cv.dl, ImVec2((b0.x + b1.x) * 0.5f, b1.y - cv.d(6.0f)), cv.d(2.0f), C.hot, C.dark);
      } else {
        const ImU32 bt = (note == hoverNote) ? theme::mix(kBlackTop, C.hot, 0.22f) : kBlackTop;
        dusk::vgradRect(cv.dl, b0, b1, bt, kBlackBot, cv.d(2.0f));
        cv.dl->AddRect(b0, b1, C.stageBorder, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 0.8f);
      }
    }
    if (hov && hoverNote >= 0) {
      a.setHint(ed::noteName(hoverNote) + "   (click or drag to strum · vertical position sets pluck velocity)");
    }
    ImGui::PopID();
  }

  dusk::end(cv);
}

// ======================================================================= Acid Bass
// K-401 Batch 3 Option A: Acid Lab & Squelch Sequencer Deck (920 x 614 Dusk Grid).
// Preserves 100% of all 105 real gl.acid parameters (25 synthesis/sequencer globals
// + 16 steps x 5 lanes) with 100% theme::pal() / theme::litRole() compliance.
constexpr float kAcidW = 920.0f, kAcidH = 614.0f;

std::string acidFmtHz(double hz) {
  char b[24];
  if (hz >= 995.0) std::snprintf(b, sizeof b, "%.1f kHz", hz / 1000.0);
  else std::snprintf(b, sizeof b, "%.0f Hz", hz);
  return b;
}

std::string acidFmtMs(double sec) {
  char b[24];
  if (sec < 0.995) std::snprintf(b, sizeof b, "%.0f ms", sec * 1000.0);
  else std::snprintf(b, sizeof b, "%.2f s", sec);
  return b;
}

std::string acidFmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%d%%", static_cast<int>(std::lround(v * 100.0)));
  return b;
}

std::string acidFmtSt(double v) {
  const int st = static_cast<int>(std::lround(v));
  char b[16];
  if (st == 0) std::snprintf(b, sizeof b, "0 st");
  else std::snprintf(b, sizeof b, "%+d st", st);
  return b;
}

std::string acidFmtRate(double hz) {
  char b[24];
  if (hz < 9.95) std::snprintf(b, sizeof b, "%.2f Hz", hz);
  else std::snprintf(b, sizeof b, "%.1f Hz", hz);
  return b;
}

void acidTopBarAccent(const dusk::Canvas& cv, float x, float y, float w, ImU32 col, float alpha = 0.82f) {
  cv.dl->AddRectFilled(cv.p(x + 1.0f, y + 1.0f), cv.p(x + w - 1.0f, y + 4.0f), theme::withAlpha(col, alpha), cv.d(3.5f),
                       ImDrawFlags_RoundCornersTop);
}

void acidDrawWaveScope(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st, ImU32 colHot, ImU32 colMod) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padL = cv.d(7.0f), padR = cv.d(7.0f), padT = cv.d(17.0f), padB = cv.d(15.0f);
  const float pw = std::max(1.0f, w - padL - padR), ph = std::max(1.0f, h - padT - padB);
  const float cy = p0.y + padT + ph * 0.52f;

  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, cy), ImVec2(p1.x - padR, cy), C.gridLine, cv.d(2.5f), cv.d(3.5f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, p0.y + padT + ph * 0.18f), ImVec2(p1.x - padR, p0.y + padT + ph * 0.18f), C.gridSub,
                   cv.d(2.0f), cv.d(4.0f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, p0.y + padT + ph * 0.82f), ImVec2(p1.x - padR, p0.y + padT + ph * 0.82f), C.gridSub,
                   cv.d(2.0f), cv.d(4.0f));

  const bool sqWave = ival(st, AcWave) >= 1;
  const float blend = std::clamp(val(st, AcBlend), 0.0f, 1.0f);
  const bool vintage = bval(st, AcVintage);
  const float pwParam = std::clamp(val(st, AcPulseWidth, 0.5f), 0.05f, 0.95f);
  const float clicks = std::clamp(val(st, AcClicks), 0.0f, 1.0f);
  const float cutoff = std::clamp(val(st, AcCutoff, 500.0f), 60.0f, 8000.0f);
  const float reso = std::clamp(val(st, AcReso, 0.7f), 0.0f, 1.0f);
  const float accent = std::clamp(val(st, AcAccent, 0.6f), 0.0f, 1.0f);
  const float drive = std::clamp(val(st, AcDrive, 0.2f), 0.0f, 1.0f);
  const float driveTone = std::clamp(val(st, AcDriveTone, 20000.0f), 500.0f, 20000.0f);
  const float effBlend = blend > 0.0005f ? blend : (sqWave ? 1.0f : 0.0f);
  const double livePw = pwParam;  // the set width (PWM sweeps around it while a note plays)

  const double drv = 1.0 + static_cast<double>(drive) * 6.0;
  const double tanhN = std::tanh(drv);
  const double ringRatio = std::clamp(2.2 + std::log2(cutoff / 60.0) * 1.15, 2.0, 9.5);
  const double toneAmt = std::clamp((std::log(driveTone) - std::log(500.0)) / (std::log(20000.0) - std::log(500.0)), 0.15, 1.0);

  constexpr int N = 128;
  ImVec2 rawPts[N + 1], acidPts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double phC = std::fmod(u * 2.5, 1.0);
    const double saw = 2.0 * phC - 1.0;
    double sq = 0.0;
    if (vintage) {
      sq = std::tanh((saw + 0.25) * 6.0) - 0.14;
    } else {
      sq = phC < livePw ? 0.92 : -0.92;
    }
    const double osc = saw * (1.0 - effBlend) + sq * effBlend;
    const float x = p0.x + padL + static_cast<float>(u) * pw;
    rawPts[i] = ImVec2(x, cy - static_cast<float>(osc) * (ph * 0.34f));

    const double ring = std::sin(6.28318530718 * phC * ringRatio) * std::exp(-phC * (2.6 + (1.0 - reso) * 2.2)) * reso * 1.12 * toneAmt;
    const double clk = clicks * 0.32 * std::exp(-phC * 28.0) * std::sin(phC * 95.0);
    const double preDrive = (osc * (0.58 + 0.25 * toneAmt) + ring + clk) * (1.0 + accent * 0.32);
    const double out = std::clamp(std::tanh(preDrive * drv * 0.62) / tanhN, -0.98, 0.98);
    acidPts[i] = ImVec2(x, cy - static_cast<float>(out) * (ph * 0.42f));
  }

  // Raw oscillator dashed cyan trace
  for (int i = 0; i < N; i += 2) {
    cv.dl->AddLine(rawPts[i], rawPts[i + 1], theme::withAlpha(colMod, C.dark ? 0.55f : 0.65f), cv.d(1.1f));
  }
  dusk::fillUnder(cv.dl, acidPts, N + 1, cy, colHot, C.dark ? 0.24f : 0.18f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, acidPts, N + 1, colHot, cv.d(1.65f), C.dark);

  // Header & footer labels
  const float fs = cv.font(9.0f);
  ImGui::PushFont(app().fontMonoBold, fs);
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(4.0f)), C.textFaint, "POST-DRIVE ACID WAVE");
  ImGui::PopFont();

  char blendBuf[64];
  const int sqPct = static_cast<int>(std::lround(effBlend * 100.0f));
  const int sawPct = 100 - sqPct;
  const char* sqTag = vintage ? "V-SQR" : "SQR";
  if (sqPct == 0) std::snprintf(blendBuf, sizeof blendBuf, "SAW 100%%");
  else if (sawPct == 0) std::snprintf(blendBuf, sizeof blendBuf, "%s 100%%", sqTag);
  else std::snprintf(blendBuf, sizeof blendBuf, "SAW %d%% \xC2\xB7 %s %d%%", sawPct, sqTag, sqPct);
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const ImVec2 bsz = ui::TextSizeExact(blendBuf);
  cv.dl->AddText(ImVec2(p1.x - padR - bsz.x, p0.y + cv.d(4.0f)), colMod, blendBuf);

  const float botY = p1.y - cv.d(12.0f);
  cv.dl->AddText(ImVec2(p0.x + padL, botY), C.textFaint, "RAW OSC (DASH)");
  char drvBuf[28];
  std::snprintf(drvBuf, sizeof drvBuf, "TANH DRIVE %d%%", static_cast<int>(std::lround(drive * 100.0f)));
  const ImVec2 dsz = ui::TextSizeExact(drvBuf);
  cv.dl->AddText(ImVec2(p1.x - padR - dsz.x, botY), colHot, drvBuf);
  ImGui::PopFont();
}

void acidDrawFilterBode(App& a, const PluginTarget& t, const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st,
                        ImU32 colHot, ImU32 colMod, ImU32 colRose) {
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padL = cv.d(26.0f), padR = cv.d(8.0f), padT = cv.d(17.0f), padB = cv.d(15.0f);
  const float pw = std::max(1.0f, w - padL - padR), ph = std::max(1.0f, h - padT - padB);
  constexpr double kFMin = 20.0, kFMax = 20000.0;
  const double logSpan = std::log10(kFMax) - std::log10(kFMin);
  auto fToX = [&](double f) {
    const double u = std::clamp((std::log10(std::clamp(f, kFMin, kFMax)) - std::log10(kFMin)) / logSpan, 0.0, 1.0);
    return p0.x + padL + static_cast<float>(u) * pw;
  };
  const float y0 = p0.y + padT + ph * 0.44f;
  auto dbToY = [&](double db) {
    return std::clamp(y0 - static_cast<float>(db) * (ph * 0.48f / 22.0f), p0.y + padT + cv.d(2.0f), p0.y + padT + ph - cv.d(2.0f));
  };

  const double cutoff = std::clamp(static_cast<double>(val(st, AcCutoff, 500.0f)), 60.0, 8000.0);
  const double reso = std::clamp(static_cast<double>(val(st, AcReso, 0.7f)), 0.0, 1.0);
  const double envMod = std::clamp(static_cast<double>(val(st, AcEnvMod, 0.55f)), 0.0, 1.0);
  const double accent = std::clamp(static_cast<double>(val(st, AcAccent, 0.6f)), 0.0, 1.0);
  const double hp = std::clamp(static_cast<double>(val(st, AcHighPass, 10.0f)), 10.0, 500.0);
  const double driveTone = std::clamp(static_cast<double>(val(st, AcDriveTone, 20000.0f)), 500.0, 20000.0);

  // Shaded HP cut zone (< hp) & Drive Tone ceiling (> driveTone)
  const float xHp = fToX(hp), xDt = fToX(driveTone);
  if (hp > 10.5) {
    cv.dl->AddRectFilled(ImVec2(p0.x + padL, p0.y + padT), ImVec2(std::max(p0.x + padL + cv.d(2.0f), xHp), p0.y + padT + ph),
                         theme::withAlpha(colRose, C.dark ? 0.10f : 0.12f));
  }
  if (driveTone < 19900.0) {
    cv.dl->AddRectFilled(ImVec2(xDt, p0.y + padT), ImVec2(p0.x + padL + pw, p0.y + padT + ph),
                         theme::withAlpha(P.dark ? P.surface950 : P.surface700, C.dark ? 0.45f : 0.28f));
  }

  // Frequency & dB grid
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  static constexpr double kFreqTicks[5] = {50.0, 200.0, 1000.0, 5000.0, 16000.0};
  static const char* kFreqLbls[5] = {"50", "200", "1k", "5k", "16k"};
  for (int i = 0; i < 5; ++i) {
    const float fx = fToX(kFreqTicks[i]);
    dusk::dashedLine(cv.dl, ImVec2(fx, p0.y + padT), ImVec2(fx, p0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(4.0f));
    const ImVec2 ts = ui::TextSizeExact(kFreqLbls[i]);
    cv.dl->AddText(ImVec2(fx - ts.x * 0.5f, p1.y - cv.d(12.0f)), C.textFaint, kFreqLbls[i]);
  }
  static constexpr int kDbTicks[4] = {12, 0, -12, -24};
  static const char* kDbLbls[4] = {"+12", "0", "-12", "-24"};
  for (int i = 0; i < 4; ++i) {
    const float dy = dbToY(kDbTicks[i]);
    dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, dy), ImVec2(p0.x + padL + pw, dy), kDbTicks[i] == 0 ? C.gridLine : C.gridSub,
                     cv.d(2.0f), cv.d(4.0f));
    const ImVec2 ts = ui::TextSizeExact(kDbLbls[i]);
    cv.dl->AddText(ImVec2(p0.x + padL - cv.d(4.0f) - ts.x, dy - ts.y * 0.5f), C.textFaint, kDbLbls[i]);
  }
  ImGui::PopFont();

  // Exact 24 dB/oct 2-stage cascaded resonant SVF LP + 1-pole HP + 1-pole Drive Tone
  constexpr int N = 108;
  auto evalCurve = [&](double fc, double rs, ImVec2 outPts[N + 1], ImVec2& peakOut) {
    const double q1 = 0.707 + rs * 0.6 * 2.2;
    const double q2 = 0.707 + rs * 5.8;
    peakOut = ImVec2(p0.x + padL, p1.y);
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double f = kFMin * std::pow(kFMax / kFMin, u);
      const double r = f / fc;
      const double m1 = 1.0 / std::sqrt(std::pow(1.0 - r * r, 2.0) + std::pow(r / q1, 2.0));
      const double m2 = 1.0 / std::sqrt(std::pow(1.0 - r * r, 2.0) + std::pow(r / q2, 2.0));
      const double mHp = hp > 10.5 ? (f / hp) / std::sqrt(1.0 + std::pow(f / hp, 2.0)) : 1.0;
      const double mDt = driveTone < 19900.0 ? 1.0 / std::sqrt(1.0 + std::pow(f / driveTone, 2.0)) : 1.0;
      const double db = std::clamp(20.0 * std::log10(std::max(1e-4, m1 * m2 * mHp * mDt)), -28.0, 18.0);
      outPts[i] = ImVec2(p0.x + padL + static_cast<float>(u) * pw, dbToY(db));
      if (outPts[i].y < peakOut.y) peakOut = outPts[i];
    }
  };

  const double fcEnv = std::clamp(cutoff * std::pow(2.0, envMod * 4.5 * 0.55), 30.0, 14500.0);
  const double fcAcc = std::clamp(cutoff * std::pow(2.0, envMod * (1.0 + accent) * 4.5 * 0.42), 30.0, 16000.0);
  const double rsAcc = std::min(0.97, reso * (1.0 + accent * 0.25));

  ImVec2 ptsBase[N + 1], ptsEnv[N + 1], ptsAcc[N + 1];
  ImVec2 pkB, pkE, pkA;
  evalCurve(fcAcc, rsAcc, ptsAcc, pkA);
  evalCurve(fcEnv, reso, ptsEnv, pkE);
  evalCurve(cutoff, reso, ptsBase, pkB);

  // Dashed rose Accented sweep curve
  if (accent > 0.01 && envMod > 0.01) {
    for (int i = 0; i < N; i += 2) {
      cv.dl->AddLine(ptsAcc[i], ptsAcc[i + 1], theme::withAlpha(colRose, 0.85f), cv.d(1.25f));
    }
  }
  // Solid cyan Normal env sweep curve
  if (envMod > 0.01) {
    cv.dl->AddPolyline(ptsEnv, N + 1, theme::withAlpha(colMod, 0.85f), 0, cv.d(1.35f));
  }
  // Glowing amber Base cutoff curve + gradient fill
  dusk::fillUnder(cv.dl, ptsBase, N + 1, p0.y + padT + ph, colHot, C.dark ? 0.26f : 0.18f, 0.0f, p0.y + padT);
  dusk::glowPoly(cv.dl, ptsBase, N + 1, colHot, cv.d(1.8f), C.dark);

  // Sweep trajectory & glowing peak dots snapped directly to curve maxima
  if (envMod > 0.01) {
    dusk::dashedLine(cv.dl, pkB, accent > 0.01 ? pkA : pkE, theme::withAlpha(colMod, 0.72f), cv.d(2.0f), cv.d(2.5f), cv.d(1.1f));
    dusk::glowDot(cv.dl, pkE, cv.d(2.6f), colMod, C.dark);
    if (accent > 0.01) dusk::glowDot(cv.dl, pkA, cv.d(2.9f), colRose, C.dark);
  }
  cv.dl->AddCircleFilled(pkB, cv.d(3.4f), C.wellBg, 16);
  cv.dl->AddCircle(pkB, cv.d(3.4f), colHot, 16, cv.d(1.8f));

  // HP & Drive Tone dashed vertical curtains
  if (hp > 10.5) dusk::dashedLine(cv.dl, ImVec2(xHp, p0.y + padT), ImVec2(xHp, p0.y + padT + ph), theme::withAlpha(colRose, 0.65f), cv.d(2.0f), cv.d(2.5f));
  if (driveTone < 19900.0) dusk::dashedLine(cv.dl, ImVec2(xDt, p0.y + padT), ImVec2(xDt, p0.y + padT + ph), theme::withAlpha(C.textDim, 0.55f), cv.d(2.0f), cv.d(2.5f));

  // Header inside well
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(4.0f)), C.textFaint, "FILTER \xC2\xB7 ENVELOPE & ACCENT SWEEP");
  ImGui::PopFont();
  char infoBuf[48];
  std::snprintf(infoBuf, sizeof infoBuf, "%s \xC2\xB7 Q %d%% \xC2\xB7 ACC +%d%%", acidFmtHz(cutoff).c_str(),
                static_cast<int>(std::lround(reso * 100.0)), static_cast<int>(std::lround(accent * 100.0)));
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const ImVec2 isz = ui::TextSizeExact(infoBuf);
  cv.dl->AddText(ImVec2(p1.x - padR - isz.x, p0.y + cv.d(4.0f)), colHot, infoBuf);
  ImGui::PopFont();

  dusk::graphDrag(a, t, "##acid_bode", p0, p1, AcCutoff, AcReso, "Filter: drag sideways for the cutoff, up and down for the resonance");
}

void acidDrawEnvSlideScope(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, const PluginState& st, ImU32 colHot, ImU32 colMod, ImU32 colLed) {
  const auto& C = cv.c;
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padL = cv.d(7.0f), padR = cv.d(7.0f), padT = cv.d(17.0f), padB = cv.d(15.0f);
  const float pw = std::max(1.0f, w - padL - padR), ph = std::max(1.0f, h - padT - padB);
  const float yBot = p0.y + padT + ph, yTop = p0.y + padT + cv.d(4.0f);

  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, yBot), ImVec2(p1.x - padR, yBot), C.gridLine, cv.d(2.5f), cv.d(3.5f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, p0.y + padT + ph * 0.5f), ImVec2(p1.x - padR, p0.y + padT + ph * 0.5f), C.gridSub,
                   cv.d(2.0f), cv.d(4.0f));

  const double dec = std::clamp(static_cast<double>(val(st, AcDecay, 0.25f)), 0.03, 2.0);
  const double accDec = std::clamp(static_cast<double>(val(st, AcAccentDecay, 0.25f)), 0.03, 2.0);
  const double slide = std::clamp(static_cast<double>(val(st, AcSlide, 0.06f)), 0.01, 0.5);
  const double spanMs = std::clamp(std::max({dec, accDec, slide}) * 1900.0, 400.0, 2400.0);

  constexpr int N = 64;
  ImVec2 decPts[N + 1], accPts[N + 1], slidePts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double u = static_cast<double>(i) / static_cast<double>(N);
    const double tMs = u * spanMs;
    const double vNorm = std::exp(-tMs / (dec * 300.0)) * 0.70;
    const double vAcc = std::exp(-tMs / (accDec * 300.0)) * 0.98;
    const double vSlide = 1.0 - std::exp(-tMs / (slide * 300.0));
    const float x = p0.x + padL + static_cast<float>(u) * pw;
    decPts[i] = ImVec2(x, yBot - static_cast<float>(vNorm) * (yBot - yTop));
    accPts[i] = ImVec2(x, yBot - static_cast<float>(vAcc) * (yBot - yTop));
    slidePts[i] = ImVec2(x, yBot - static_cast<float>(0.14 + vSlide * 0.38) * (yBot - yTop));
  }

  for (int i = 0; i < N; i += 2) {
    cv.dl->AddLine(slidePts[i], slidePts[i + 1], theme::withAlpha(colLed, 0.88f), cv.d(1.3f));
  }
  dusk::fillUnder(cv.dl, decPts, N + 1, yBot, colMod, C.dark ? 0.20f : 0.14f, 0.0f, yTop);
  dusk::glowPoly(cv.dl, decPts, N + 1, colMod, cv.d(1.5f), C.dark);
  dusk::glowPoly(cv.dl, accPts, N + 1, colHot, cv.d(1.65f), C.dark);

  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(4.0f)), C.textFaint, "DECAY \xC2\xB7 ACCENT \xC2\xB7 SLIDE");
  ImGui::PopFont();

  char decBuf[24], accBuf[24], sldBuf[24];
  std::snprintf(decBuf, sizeof decBuf, "DEC %s", acidFmtMs(dec).c_str());
  std::snprintf(accBuf, sizeof accBuf, "ACC %s", acidFmtMs(accDec).c_str());
  std::snprintf(sldBuf, sizeof sldBuf, "SLD %s", acidFmtMs(slide).c_str());
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const float botY = p1.y - cv.d(12.0f);
  cv.dl->AddText(ImVec2(p0.x + padL, botY), colMod, decBuf);
  const ImVec2 asz = ui::TextSizeExact(accBuf);
  cv.dl->AddText(ImVec2(p0.x + padL + pw * 0.51f - asz.x * 0.5f, botY), colHot, accBuf);
  const ImVec2 ssz = ui::TextSizeExact(sldBuf);
  cv.dl->AddText(ImVec2(p1.x - padR - ssz.x, botY), colLed, sldBuf);
  ImGui::PopFont();
}

void acidDrawDriveTransfer(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, float drive, ImU32 colHot) {
  const auto& C = cv.c;
  const float padL = cv.d(5.0f), padR = cv.d(5.0f), padT = cv.d(16.0f), padB = cv.d(5.0f);
  const float pw = std::max(1.0f, (p1.x - p0.x) - padL - padR), ph = std::max(1.0f, (p1.y - p0.y) - padT - padB);
  const float cx = p0.x + padL + pw * 0.5f, cy = p0.y + padT + ph * 0.5f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, cy), ImVec2(p1.x - padR, cy), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  dusk::dashedLine(cv.dl, ImVec2(cx, p0.y + padT), ImVec2(cx, p0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padL, p0.y + padT + ph), ImVec2(p0.x + padL + pw, p0.y + padT), C.gridLine, cv.d(2.0f), cv.d(2.5f));

  const double drv = 1.0 + static_cast<double>(std::clamp(drive, 0.0f, 1.0f)) * 6.0;
  const double tanhN = std::tanh(drv);
  constexpr int N = 36;
  ImVec2 pts[N + 1];
  for (int i = 0; i <= N; ++i) {
    const double x = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(N);
    const double y = std::tanh(x * drv) / tanhN;
    pts[i] = ImVec2(cx + static_cast<float>(x) * pw * 0.46f, cy - static_cast<float>(y) * ph * 0.44f);
  }
  dusk::glowPoly(cv.dl, pts, N + 1, colHot, cv.d(1.55f), C.dark);
  ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
  cv.dl->AddText(ImVec2(p0.x + padL, p0.y + cv.d(3.5f)), C.textFaint, "SAT");
  ImGui::PopFont();
  char pct[16];
  std::snprintf(pct, sizeof pct, "%d%%", static_cast<int>(std::lround(drive * 100.0f)));
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const ImVec2 ps = ui::TextSizeExact(pct);
  cv.dl->AddText(ImVec2(p1.x - padR - ps.x, p0.y + cv.d(3.5f)), colHot, pct);
  ImGui::PopFont();
}

void editorAcidFl(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, kAcidW, kAcidH, 38);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const ImU32 colHot = C.hot;
  const ImU32 colMod = C.mod;
  const ImU32 colLed = C.led;
  const ImU32 colViolet = theme::litRole(theme::role::kStamp);
  const ImU32 colRose = theme::litRole(theme::role::kMute);
  const ImU32 colBeatAlt = theme::withAlpha(P.dark ? P.paper : P.ink, C.dark ? 0.032f : 0.040f);

  // ---- Top Strip (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 896, 30);
    dusk::caption(cv, 22, 18, 280, "MONO VOICE");
  }
  if (b2ed::items(t)) {
  dusk::togglePill(a, t, cv, AcSeqOn, 454, 12, 96, 22, "Sequencer", true, colLed);
  static const char* kWaveLabels[2] = {"Saw", "Square"};
  dusk::segSwitch(a, t, cv, AcWave, 558, 12, 114, 22, kWaveLabels, 2, 9.8f);
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 140);  // (the step count and meter next to the switches on the header row)
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  const char* modeBadge = "16 STEPS";
  const ImVec2 mbsz = ui::TextSizeExact(modeBadge);
  cv.dl->AddText(ImVec2(cv.p(872, 18).x - mbsz.x, cv.p(0, 18).y), C.textFaint, modeBadge);
  ImGui::PopFont();
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 884, 13, 10, 20, outDb, false, 48.0f);  // the instrument's output (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Row 1: 3 Synchronised Live DSP Visualisers (y=46..210, h=164)
  dusk::card(cv, 12, 46, 278, 164);
  {
    auto [wp0, wp1] = dusk::well(cv, 22, 56, 258, 144);
    acidDrawWaveScope(cv, wp0, wp1, st, colHot, colMod);
  }
  dusk::card(cv, 298, 46, 358, 164, true);
  {
    auto [bp0, bp1] = dusk::well(cv, 308, 56, 338, 144);
    acidDrawFilterBode(a, t, cv, bp0, bp1, st, colHot, colMod, colRose);
  }
  dusk::card(cv, 664, 46, 244, 164);
  {
    auto [ep0, ep1] = dusk::well(cv, 674, 56, 224, 144);
    acidDrawEnvSlideScope(cv, ep0, ep1, st, colHot, colMod, colLed);
  }

  // ---- Row 2: 3 Balanced Synthesis Cards (y=218..392, h=174)
  // 1. OSCILLATOR & PWM (x=12, w=292)
  dusk::card(cv, 12, 218, 292, 174);
  acidTopBarAccent(cv, 12, 218, 292, colMod, 0.80f);
  {
    const float bl = val(st, AcBlend);
    const bool sq = ival(st, AcWave) >= 1;
    const bool vt = bval(st, AcVintage);
    const char* wTag = bl > 0.005f ? (vt ? "SAW + V-SQR" : "SAW + SQR") : (sq ? (vt ? "V-SQUARE" : "SQUARE") : "SAW");
    dusk::caption(cv, 24, 228, 268, "OSCILLATOR & PWM", wTag, colMod);
  }
  dusk::knob(a, t, cv, AcTuning, 50, 248, 30, "Tuning", 64, 0, false, acidFmtSt);
  dusk::knob(a, t, cv, AcBlend, 118, 248, 30, "Blend", 64, colMod, false, acidFmtPct);
  dusk::knob(a, t, cv, AcPulseWidth, 186, 248, 30, "Pulse W", 64, colMod, false, acidFmtPct);
  dusk::knob(a, t, cv, AcClicks, 254, 248, 30, "Clicks", 64, colHot, false, acidFmtPct);
  dusk::knob(a, t, cv, AcPwmRate, 60, 320, 28, "PWM Rate", 72, colMod, false, acidFmtRate);
  dusk::knob(a, t, cv, AcPwmDepth, 138, 320, 28, "PWM Depth", 72, colMod, false, acidFmtPct);
  dusk::togglePill(a, t, cv, AcVintage, 190, 328, 102, 24, "Vintage Sqr", true, colLed);

  // 2. FILTER & ACCENT (x=312, w=344)
  dusk::card(cv, 312, 218, 344, 174, true);
  acidTopBarAccent(cv, 312, 218, 344, colHot, 0.88f);
  dusk::caption(cv, 324, 228, 320, "FILTER & ACCENT", "24 dB/OCT", colHot);
  dusk::knob(a, t, cv, AcCutoff, 358, 244, 36, "Cutoff", 76, colHot, true, acidFmtHz);
  dusk::knob(a, t, cv, AcReso, 442, 244, 36, "Resonance", 76, colHot, true, acidFmtPct);
  dusk::knob(a, t, cv, AcEnvMod, 526, 244, 36, "Env Mod", 76, colMod, false, acidFmtPct);
  dusk::knob(a, t, cv, AcDecay, 610, 244, 36, "Decay", 76, colMod, false, acidFmtMs);
  dusk::knob(a, t, cv, AcAccent, 358, 320, 28, "Accent", 76, colRose, false, acidFmtPct);
  dusk::knob(a, t, cv, AcAccentDecay, 442, 320, 28, "Acc Decay", 76, colRose, false, acidFmtMs);
  dusk::knob(a, t, cv, AcHighPass, 526, 320, 28, "High-Pass", 76, 0, false, acidFmtHz);
  dusk::knob(a, t, cv, AcKeyFollow, 610, 320, 28, "Key Follow", 76, 0, false, acidFmtPct);

  // 3. DRIVE · SLIDE · MASTER (x=664, w=244)
  dusk::card(cv, 664, 218, 244, 174);
  acidTopBarAccent(cv, 664, 218, 244, colLed, 0.80f);
  dusk::caption(cv, 676, 228, 220, "DRIVE \xC2\xB7 SLIDE \xC2\xB7 MASTER", "TANH SAT", colLed);
  dusk::knob(a, t, cv, AcDrive, 704, 246, 34, "Drive", 64, colHot, false, acidFmtPct);
  dusk::knob(a, t, cv, AcDriveTone, 772, 248, 30, "Drive Tone", 68, 0, false, acidFmtHz);
  {
    auto [sp0, sp1] = dusk::well(cv, 818, 246, 78, 56);
    acidDrawDriveTransfer(cv, sp0, sp1, val(st, AcDrive, 0.2f), colHot);
  }
  dusk::knob(a, t, cv, AcSlide, 704, 320, 28, "Slide Time", 66, colLed, false, acidFmtMs);
  dusk::knob(a, t, cv, AcAccentThresh, 774, 320, 28, "Acc Thresh", 68, colRose, false, acidFmtPct);
  dusk::knob(a, t, cv, AcVolume, 854, 317, 34, "Volume", 68, colLed, true, acidFmtPct);

  // ---- Row 3: Luminous 16-Step Acid Sequencer (x=12, y=400, w=896, h=204)
  const bool seqOn = bval(st, AcSeqOn);
  dusk::card(cv, 12, 400, 896, 204);
  {
    // Clickable power icon + sequencer title
    ImGui::SetCursorScreenPos(cv.p(20, 406));
    if (ImGui::InvisibleButton("##ac_seq_hdr", cv.sz(190, 22))) a.doc.setParam(t.pid(AcSeqOn), seqOn ? 0.0 : 1.0, false);
    pui::paramMenuItem(a, t.pid(AcSeqOn));  // automation, MIDI link and macro menu
    if (ImGui::IsItemHovered()) a.setHint(seqOn ? "Click to disable internal 16-step sequencer" : "Click to enable internal 16-step sequencer");
    dusk::cardTitle(cv, 22, 409, "16-STEP ACID SEQUENCER", seqOn, true, colHot);
  }
  dusk::valueBar(a, t, cv, AcSeqLength, 222, 406, 76, 20, "Steps", colHot,
                 [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });
  dusk::valueBar(a, t, cv, AcSeqShuffle, 304, 406, 96, 20, "Shuffle", colMod, acidFmtPct);
  dusk::valueBar(a, t, cv, AcSeqGate, 406, 406, 92, 20, "Gate", colLed, acidFmtPct);

  // Compact colour legend
  {
    struct Leg {
      float x;
      ImU32 col;
      const char* txt;
    };
    const Leg legs[4] = {{514, colLed, "Note"}, {560, colViolet, "Tie"}, {598, colMod, "Slide"}, {646, colHot, "Accent"}};
    ImGui::PushFont(nullptr, cv.font(9.2f));
    for (const auto& lg : legs) {
      cv.dl->AddCircleFilled(cv.p(lg.x, 416), cv.d(3.0f), lg.col, 12);
      cv.dl->AddText(cv.p(lg.x + 7.0f, 410.5f), C.textDim, lg.txt);
    }
    ImGui::PopFont();
  }

  // Clear & Rand action buttons
  auto actionBtn = [&](const char* id, float x, float y, float w, float h, const char* lbl, const char* hint) {
    const ImVec2 p0 = cv.p(x, y), p1 = cv.p(x + w, y + h);
    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton(id, cv.sz(w, h));
    const bool hov = ImGui::IsItemHovered();
    const float r = cv.d(3.0f);
    dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(C.raisedTop, C.text, 0.10f) : C.raisedTop, C.raisedBot, r);
    cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), C.cardSheen, 1.0f);
    cv.dl->AddRect(p0, p1, hov ? C.onBorder : C.raisedBorder, r, 0, 1.0f);
    ImGui::PushFont(nullptr, cv.font(9.6f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.6f), p0, p1, hov ? C.textHi : C.text, lbl);
    ImGui::PopFont();
    if (hov && hint) a.setHint(hint);
    return clicked;
  };
  if (actionBtn("##acclr", 792, 406, 50, 20, "Clear", "Clear all gates, accents and slides")) {
    PluginState ns = st;
    for (int k = 0; k < kAcSteps; ++k) {
      ns.params[static_cast<size_t>(acStep(k, AcStepGate))] = 0;
      ns.params[static_cast<size_t>(acStep(k, AcStepAccent))] = 0;
      ns.params[static_cast<size_t>(acStep(k, AcStepSlide))] = 0;
    }
    setPluginState(a, t, ns, "clear sequence");
  }
  if (actionBtn("##acrnd", 848, 406, 50, 20, "Rand", "Randomize the 16-step acid sequence")) {
    PluginState ns = st;
    uint32_t r = static_cast<uint32_t>(ImGui::GetFrameCount()) * 2654435761u + 7u;
    auto rnd = [&r](int m) {
      r ^= r << 13, r ^= r >> 17, r ^= r << 5;
      return static_cast<int>(r % static_cast<uint32_t>(m));
    };
    static const int scale[7] = {0, 3, 5, 7, 10, 12, 0};
    for (int k = 0; k < kAcSteps; ++k) {
      ns.params[static_cast<size_t>(acStep(k, AcStepNote))] = static_cast<float>(scale[rnd(7)]);
      ns.params[static_cast<size_t>(acStep(k, AcStepOctave))] = static_cast<float>(rnd(5) == 0 ? 2 : rnd(6) == 0 ? 0 : 1);
      ns.params[static_cast<size_t>(acStep(k, AcStepGate))] = static_cast<float>(rnd(4) == 0 ? 0 : rnd(6) == 0 ? 2 : 1);
      ns.params[static_cast<size_t>(acStep(k, AcStepAccent))] = rnd(4) == 0 ? 1.f : 0.f;
      ns.params[static_cast<size_t>(acStep(k, AcStepSlide))] = rnd(5) == 0 ? 1.f : 0.f;
    }
    setPluginState(a, t, ns, "randomize sequence");
  }

  // 5 Step Lanes: PITCH, OCT, GATE, SLIDE, ACCENT + Step LED Strip
  const int seqLen = std::clamp(ival(st, AcSeqLength, 16), 1, kAcSteps);
  int playStep = -1;
  if (a.engine.playing() && seqOn) {
    playStep = static_cast<int>(std::fmod(a.engine.position() / std::max(1, a.doc.song().ppq) * 4.0, static_cast<double>(seqLen)));
  }

  const float gridX = 72.0f, gridW = 824.0f;
  const float colW = gridW / static_cast<float>(kAcSteps);
  const float topLaneY = 434.0f, laneH = 22.0f, laneGap = 4.0f, cellGap = 3.0f;
  const float totalLanesH = 5.0f * (laneH + laneGap) + 28.0f;

  // Beat-group background columns (groups 2 & 4 subtle lift)
  for (int b = 0; b < 4; ++b) {
    if (b % 2 == 1) {
      const float bx = gridX + static_cast<float>(b * 4) * colW;
      cv.dl->AddRectFilled(cv.p(bx - 1.0f, topLaneY - 2.0f), cv.p(bx + colW * 4.0f - 1.0f, topLaneY - 2.0f + totalLanesH), colBeatAlt, cv.d(3.0f));
    }
  }
  // Live playhead column highlight
  if (playStep >= 0 && playStep < kAcSteps) {
    const float px = gridX + static_cast<float>(playStep) * colW;
    cv.dl->AddRectFilled(cv.p(px - 0.5f, topLaneY - 2.0f), cv.p(px + colW - 0.5f, topLaneY - 2.0f + totalLanesH),
                         theme::withAlpha(colHot, C.dark ? 0.10f : 0.13f), cv.d(3.0f));
    cv.dl->AddRect(cv.p(px - 0.5f, topLaneY - 2.0f), cv.p(px + colW - 0.5f, topLaneY - 2.0f + totalLanesH),
                   theme::withAlpha(colHot, 0.38f), cv.d(3.0f), 0, 1.0f);
  }

  static const char* const kLaneNames[5] = {"PITCH", "OCT", "GATE", "SLIDE", "ACCENT"};
  static const char* const kNotes[13] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C+"};
  static const char* const kOcts[3] = {"-", "0", "+"};
  for (int r = 0; r < 5; ++r) {
    const float ly = topLaneY + static_cast<float>(r) * (laneH + laneGap);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(9.0f), cv.p(0, ly).y, cv.d(laneH));
    cv.dl->AddText(ImVec2(cv.p(22, 0).x, ty), C.textFaint, kLaneNames[r]);
    ImGui::PopFont();
  }

  auto drawLitCell = [&](ImVec2 q0, ImVec2 q1, ImU32 col, const char* txt, float fpt, bool inLen, bool hov) {
    const float rr = cv.d(3.0f);
    const float mul = inLen ? 1.0f : 0.38f;
    const ImU32 topC = theme::mix(C.cardTop, col, (C.dark ? 0.24f : 0.18f) * mul);
    const ImU32 botC = theme::mix(C.fieldBg, col, (C.dark ? 0.14f : 0.11f) * mul);
    dusk::vgradRect(cv.dl, q0, q1, hov ? theme::mix(topC, C.text, 0.08f) : topC, botC, rr);
    cv.dl->AddRect(q0, q1, theme::withAlpha(col, (hov ? 0.85f : 0.65f) * mul), rr, 0, 1.0f);
    cv.dl->AddRectFilled(ImVec2(q0.x + cv.d(3.0f), q1.y - cv.d(2.6f)), ImVec2(q1.x - cv.d(3.0f), q1.y - cv.d(1.0f)),
                         theme::withAlpha(col, 0.90f * mul), 1.0f);
    ImGui::PushFont(app().fontMonoBold, cv.font(fpt));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(fpt), q0, ImVec2(q1.x, q1.y - cv.d(1.5f)),
                      theme::withAlpha(col, inLen ? 1.0f : 0.55f), txt);
    ImGui::PopFont();
  };

  for (int k = 0; k < kAcSteps; ++k) {
    const float cx = gridX + static_cast<float>(k) * colW + cellGap * 0.5f;
    const float cw = colW - cellGap;
    const bool inLen = k < seqLen;
    const int gateVal = std::clamp(ival(st, acStep(k, AcStepGate)), 0, 2);
    const bool isRest = gateVal == 0;
    const bool isPlay = k == playStep;
    ImGui::PushID(700 + k);

    for (int r = 0; r < 5; ++r) {
      const float ly = topLaneY + static_cast<float>(r) * (laneH + laneGap);
      const ImVec2 q0 = cv.p(cx, ly), q1 = cv.p(cx + cw, ly + laneH);
      const int param = r == 0 ? acStep(k, AcStepNote)
                        : r == 1 ? acStep(k, AcStepOctave)
                        : r == 2 ? acStep(k, AcStepGate)
                        : r == 3 ? acStep(k, AcStepSlide)
                                 : acStep(k, AcStepAccent);
      const int v = ival(st, param);
      ImGui::PushID(r);
      ImGui::SetCursorScreenPos(q0);
      const bool click = ImGui::InvisibleButton("##ac_cell", ImVec2(q1.x - q0.x, q1.y - q0.y));
      const bool hov = ImGui::IsItemHovered();
      const bool rclick = hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
      pui::devItemHere(t.pid(param));
      const ImGuiIO& io = ImGui::GetIO();
      const float rr = cv.d(3.0f);

      if (r == 0) {
        // PITCH (C .. C+)
        cv.dl->AddRectFilled(q0, q1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, rr);
        cv.dl->AddRect(q0, q1, hov ? C.onBorder : C.fieldBorder, rr, 0, 1.0f);
        const char* txt = kNotes[std::clamp(v, 0, 12)];
        const ImU32 tc = !inLen || isRest ? C.textFaint : (isPlay ? colHot : C.textHi);
        ImGui::PushFont(!isRest && inLen ? app().fontMonoBold : app().fontMono, cv.font(9.4f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.4f), q0, q1, tc, txt);
        ImGui::PopFont();
      } else if (r == 1) {
        // OCT (- / 0 / +)
        cv.dl->AddRectFilled(q0, q1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.25f) : C.fieldBg, rr);
        cv.dl->AddRect(q0, q1, hov ? C.onBorder : C.fieldBorder, rr, 0, 1.0f);
        const int ov = std::clamp(v, 0, 2);
        const ImU32 oc = !inLen || isRest ? C.textFaint : (ov == 2 ? colHot : ov == 0 ? colMod : C.textDim);
        ImGui::PushFont(app().fontMonoBold, cv.font(9.2f));
        theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.2f), q0, q1, oc, kOcts[ov]);
        ImGui::PopFont();
      } else if (r == 2) {
        // GATE (Rest / Note / Tie)
        if (v == 1) {
          drawLitCell(q0, q1, colLed, "NOTE", 8.2f, inLen, hov);
        } else if (v == 2) {
          drawLitCell(q0, q1, colViolet, "TIE", 8.2f, inLen, hov);
        } else {
          dusk::vgradRect(cv.dl, q0, q1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : theme::withAlpha(C.raisedTop, inLen ? 0.65f : 0.35f),
                          theme::withAlpha(C.raisedBot, inLen ? 0.65f : 0.35f), rr);
          cv.dl->AddRect(q0, q1, theme::withAlpha(C.raisedBorder, inLen ? 0.75f : 0.40f), rr, 0, 1.0f);
          ImGui::PushFont(app().fontMono, cv.font(10.0f));
          theme::centreText(cv.dl, ImGui::GetFont(), cv.font(10.0f), q0, q1, C.textFaint, "\xC2\xB7");
          ImGui::PopFont();
        }
      } else if (r == 3) {
        // SLIDE (+ luminous cyan inter-step slide bridge!)
        if (v != 0) {
          drawLitCell(q0, q1, colMod, "SLD", 8.2f, inLen, hov);
          if (k + 1 < seqLen) {
            const float by = (q0.y + q1.y) * 0.5f;
            cv.dl->AddLine(ImVec2(q1.x - cv.d(0.5f), by), ImVec2(q1.x + cv.d(cellGap + 1.0f), by), colMod, cv.d(2.4f));
          }
        } else {
          dusk::vgradRect(cv.dl, q0, q1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : theme::withAlpha(C.raisedTop, inLen ? 0.58f : 0.30f),
                          theme::withAlpha(C.raisedBot, inLen ? 0.58f : 0.30f), rr);
          cv.dl->AddRect(q0, q1, theme::withAlpha(C.raisedBorder, inLen ? 0.70f : 0.35f), rr, 0, 1.0f);
        }
      } else {
        // ACCENT
        if (v != 0) {
          drawLitCell(q0, q1, colHot, "ACC", 8.2f, inLen, hov);
        } else {
          dusk::vgradRect(cv.dl, q0, q1, hov ? theme::mix(C.raisedTop, C.text, 0.08f) : theme::withAlpha(C.raisedTop, inLen ? 0.58f : 0.30f),
                          theme::withAlpha(C.raisedBot, inLen ? 0.58f : 0.30f), rr);
          cv.dl->AddRect(q0, q1, theme::withAlpha(C.raisedBorder, inLen ? 0.70f : 0.35f), rr, 0, 1.0f);
        }
      }

      if (click || rclick || (hov && io.MouseWheel != 0.0f)) {
        const int dir = (rclick || io.MouseWheel < 0.0f) ? -1 : 1;
        const int nv = r == 0 ? (v + dir + 13) % 13
                       : r == 1 ? (v + dir + 3) % 3
                       : r == 2 ? (v + dir + 3) % 3
                                : 1 - (v != 0 ? 1 : 0);
        a.doc.setParam(t.pid(param), static_cast<double>(nv), false);
      }
      if (hov) a.setHint(std::string("Step ") + std::to_string(k + 1) + " " + kLaneNames[r] + "   (click, right-click or wheel to change)");
      ImGui::PopID();
    }

    // Step LED & number strip
    const float ledY = topLaneY + 5.0f * (laneH + laneGap) + 7.0f;
    const ImVec2 lc = cv.p(gridX + (static_cast<float>(k) + 0.5f) * colW, ledY);
    if (isPlay) {
      dusk::glowDot(cv.dl, lc, cv.d(3.2f), colHot, C.dark);
    } else {
      cv.dl->AddCircleFilled(lc, cv.d(2.8f), C.fieldBg, 12);
      cv.dl->AddCircle(lc, cv.d(2.8f), inLen ? C.textFaint : theme::withAlpha(C.textFaint, 0.4f), 12, 1.0f);
      if (!inLen) cv.dl->AddLine(ImVec2(lc.x - cv.d(4.0f), lc.y), ImVec2(lc.x + cv.d(4.0f), lc.y), C.textFaint, 1.0f);
    }
    char num[8];
    std::snprintf(num, sizeof num, "%d", k + 1);
    ImGui::PushFont(isPlay ? app().fontMonoBold : app().fontMono, cv.font(9.0f));
    const ImVec2 nsz = ui::TextSizeExact(num);
    cv.dl->AddText(ImVec2(lc.x - nsz.x * 0.5f, cv.p(0, ledY + 7.0f).y),
                   isPlay ? colHot : (!inLen ? theme::withAlpha(C.textFaint, 0.45f) : (k % 4 == 0 ? C.textDim : C.textFaint)), num);
    ImGui::PopFont();
    ImGui::PopID();
  }
  {
    const float ledY = topLaneY + 5.0f * (laneH + laneGap) + 4.0f;
    ImGui::PushFont(app().fontMonoBold, cv.font(9.0f));
    cv.dl->AddText(cv.p(22, ledY), C.textFaint, "STEP");
    ImGui::PopFont();
  }

  dusk::end(cv);
}

// B2: each editor's top bar on the plugin header row (b2ed strip pass): design x range, centre line, pull.
const pui::HeaderPartsReg kHdrPluck("gl.pluck", b2ed::stripParts<editorPluckFl, 248, 814, 25, 176>);
const pui::HeaderPartsReg kHdrAcid("gl.acid", b2ed::stripParts<editorAcidFl, 454, 895, 23, 140>);

}  // namespace

// Entry point (called before the older built-in editors).
bool drawFlSynthEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty == "gl.kick") editorKickFl(a, t, width);
  else if (ty == "gl.snare") editorSnareFl(a, t, width);
  else if (ty == "gl.hat") editorHatFl(a, t, width);
  else if (ty == "gl.clap") editorClapFl(a, t, width);
  else if (ty == "gl.pluck") editorPluckFl(a, t, width);
  else if (ty == "gl.acid") editorAcidFl(a, t, width);
  else return drawFlSynthEditor2(a, t, width);
  return true;
}

}  // namespace gl
