// Gridline — Twin String editor (gl.twinstring), 1240 x 684 design, one page:
//   title band: wordmark and tagline; Octave, Fine tune and the engine switch (Waveguide / Reference);
//   row 1 (two knob rows, seventeen equal cells): Exciter (noise, rate, drive, low cut, its resonance; the
//     high cut with its resonance and envelope), Strings (A and B: decay, damping, shape, offset, invert),
//     Comb (level, feedback, ratio, their inverts, string B's ratio), Output (mix, spread, saturation,
//     level; the amp envelope);
//   row 2: the eight body bands (on, frequency, feedback);
//   row 3: the eight modulation slots (source, amount, negative, target);
//   row 4 (one knob row, twenty-one equal cells): the free envelope and LFO rate, Delay, Chorus, Reverb.
// Times, levels and rates read out by the selected engine's own law (twinstring_dsp.cpp through
// strings_laws.h; twinref_dsp.cpp); where an engine has no simple unit law the value shows as a percentage.
// The spare parameter of the reference layout has no control.
#include <cmath>
#include "../spacefx/hb2_row.h"
#include "b21_ui.h"
#include "strings.h"
#include "strings_laws.h"

namespace gl::packs::models {

void drawTwinString(App& a, const PluginTarget& t, float width);

namespace {

using namespace strs;
using namespace b21;

constexpr float kW = 1240.0f, kH = 684.0f;
constexpr const char* kType = "gl.twinstring";
using Fmt = std::function<std::string(double)>;

double p5(double v) { return v * v * v * v * v; }

constexpr float kTy = 7, kEngW = 220, kFineW = 160, kOctW = 112;
constexpr float kEngX = kW - kPad - kEngW, kFineX = kEngX - kGap - kFineW, kOctX = kFineX - kGap - kOctW;
// The band's right slot before the engine: Octave and Fine tune.
void tuneSlot(App& a, const PluginTarget& t, const Canvas& cv, bool ref) {
  const ImU32 outCol = theme::litRole(theme::role::kSnap);
  const Fmt fine = [ref](double v) {
    return fmt("%+.2f st", ref ? std::clamp(static_cast<int>(v * 198.0 - 99.0), -99, 99) * 0.01 : law::tsFineSemis(v));
  };
  k401fx::combo(a, t, cv, TsTranspose, kOctX, kTy, kOctW, kCtl);
  hintOver(a, cv, kOctX, kTy, kOctW, kCtl, i18n::tr("Octave: transposes the instrument in octaves   (click for the list · right-click for menu)"));
  lg::valueBar(a, t, cv, TsTune, kFineX, kTy, kFineW, kCtl, "Fine", outCol, fine);
}
// B2: Octave, Fine tune and the engine on the plugin header row.
pui::HeaderParts twinHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row()
      .slot(kOctX, kFineX + kFineW, kTy, kCtl,
            [](App& a2, const PluginTarget& t2, const Canvas& cv) {
              const PluginState* sp = t2.state(a2.doc.song());
              if (sp) tuneSlot(a2, t2, cv, k401fx::pv(*sp, TsEngine, 1) >= 0.5f);
            })
      .choice(a, t, TsEngine, i18n::N_("Engine"),
              i18n::N_("Engine: waveguide (two delay-line strings with their own filters; older projects and the factory presets) or "
                       "reference (the reference string model; new instances and imported files)"))
      .into(p);
  return p;
}
const pui::HeaderPartsReg kTwinHeader(kType, twinHeader);

}  // namespace

void drawTwinString(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = k401fx::pv(st, TsEngine, 1) >= 0.5f;
  ImGui::PushID(kType);
  // B2: under the plugin header Octave, Fine tune and the engine are on its row (twinHeader) and the band is left
  // out; drawn alone (a device chain card) the editor keeps its band with them.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  lg::traceCanvas(cv);
  const ImU32 excCol = theme::litRole(theme::role::kSelect), strA = theme::litRole(theme::role::kLfo[0]), strB = theme::litRole(theme::role::kLfo[1]);
  const ImU32 combCol = theme::litRole(theme::role::kGraph), outCol = theme::litRole(theme::role::kSnap), bandCol = theme::litRole(theme::role::kDraw);
  const ImU32 modCol = theme::litRole(theme::role::kLfo[5]), fxCol = theme::litRole(theme::role::kLfo[2]);

  // Per-engine read-outs.
  const Fmt pct = [](double v) { return pctText(v); };
  const Fmt level = [ref](double v) { return fmt("%+.1f dB", ref ? 96.0 * v - 36.0 : -24.0 + 30.0 * std::clamp(v, 0.0, 1.0)); };
  const Fmt fine = [ref](double v) {
    return fmt("%+.2f st", ref ? std::clamp(static_cast<int>(v * 198.0 - 99.0), -99, 99) * 0.01 : law::tsFineSemis(v));
  };
  const Fmt ampA = [ref](double v) { return secText(ref ? p5(v) * 35.0 + 0.001 : law::tsAttack(v)); };
  const Fmt ampD = [ref](double v) { return secText(ref ? p5(v) * 50.0 + 0.001 : law::tsDecay(v)); };
  const Fmt sus = [ref](double v) { return pctText(ref ? v * v : v); };
  const Fmt ampR = [ref](double v) { return secText(ref ? p5(v) * 10.0 + 0.1 : law::tsRelease(v)); };
  const Fmt egA = [ref](double v) { return secText(ref ? v * v * v * 10.0 + 0.001 : law::tsAttack(v)); };
  const Fmt egR = [ref](double v) { return secText(ref ? p5(v) * 50.0 + 0.1 : law::tsRelease(v)); };
  const Fmt lfo = [ref](double v) { return hzText(ref ? v * v * v * 10.0 + 0.01 : law::tsLfoHz(v)); };
  const Fmt ring = [ref](double v) {
    if (ref) return pctText(v);
    const double s = law::tsStringT60(v);
    return s >= 120.0 ? std::string("on") : secText(s);
  };
  const Fmt combP = [ref](double v) { return ref ? pctText(v) : fmt("%.2f per", law::tsCombPeriods(v)); };
  const Fmt dlyT = [ref](double v) { return ref ? pctText(v) : secText(law::tsDelaySec(v)); };
  const Fmt revT = [ref](double v) { return ref ? pctText(v) : secText(law::tsReverbSec(v)); };
  const Fmt bandF = [ref](double v) { return ref ? pctText(v) : hzText(law::tsResHz(v)); };
  const char* pctNote = ref ? i18n::N_("shown as a share of its travel on the reference engine") : nullptr;

  // ---- title band: Octave, Fine tune, engine switch
  k401fx::titleBand(a, cv, kType, kW, hdr ? 0 : kW - kOctX + 60);
  if (!hdr) {
    tuneSlot(a, t, cv, ref);
    static const char* kEng[2] = {i18n::N_("Waveguide"), i18n::N_("Reference")};
    static const char* kEngHint[2] = {i18n::N_("two delay-line strings with their own filters (older projects and the factory presets)"),
                                      i18n::N_("the reference string model (new instances and imported files)")};
    engineSwitch(a, t, cv, TsEngine, kEngX, kTy, kEngW, kEng, kEngHint);
  }

  constexpr float pad = 10, rowK = 70;
  // ---- row 1: Exciter 5 | Strings 5 | Comb 3 | Output 4 (two knob rows)
  {
    constexpr float y = 44, h = kCapH + 2 * rowK + 6;
    const float c = (kW - 2 * kPad - 3 * kGap - 8 * pad) / 17.0f;
    float cx0 = kPad;
    auto next = [&](int n, const char* title, ImU32 col, const char* right = nullptr) {
      const float x0 = cx0, cw = n * c + 2 * pad;
      card(cv, x0, y, cw, h, i18n::tr(title), col, right ? i18n::tr(right) : nullptr);
      cx0 += cw + kGap;
      return x0 + pad;
    };
    auto X = [&](float x0, int i) { return x0 + c * (i + 0.5f); };
    const float k0 = y + kCapH + 2, k1 = k0 + rowK;
    {
      const float x0 = next(5, "EXCITER", excCol, "noise burst through a high cut");
      knob(a, t, cv, TsNoiseLevel, X(x0, 0), k0, "Noise", c, excCol, {}, "level of the noise burst that excites the strings");
      knob(a, t, cv, TsNoiseRate, X(x0, 1), k0, "Rate", c, excCol, {}, "sample rate of the noise: lower is grainier");
      knob(a, t, cv, TsDrive, X(x0, 2), k0, "Drive", c, excCol, {}, "drives the exciter into saturation");
      knob(a, t, cv, TsLoCut, X(x0, 3), k0, "Low cut", c, excCol, {}, "high pass on the exciter, follows the key");
      knob(a, t, cv, TsLoRes, X(x0, 4), k0, "Reso", c, excCol, {}, "resonance of the low cut");
      knob(a, t, cv, TsHiCut, X(x0, 0), k1, "High cut", c, excCol, {}, "low pass on the exciter, follows the key and its envelope");
      knob(a, t, cv, TsHiRes, X(x0, 1), k1, "Reso", c, excCol, {}, "resonance of the high cut");
      knob(a, t, cv, TsHiAtk, X(x0, 2), k1, "Attack", c, excCol, ref ? Fmt{} : ampA, "rise of the high cut's envelope");
      knob(a, t, cv, TsHiDec, X(x0, 3), k1, "Decay", c, excCol, ref ? Fmt{} : ampD, "fall of the high cut's envelope");
      knob(a, t, cv, TsHiSus, X(x0, 4), k1, "Sustain", c, excCol, {}, "where the high cut's envelope holds");
    }
    {
      const float x0 = next(5, "STRINGS", strA, ref ? i18n::N_("A on top, B below") : i18n::N_("A on top, B below · ring time at A4"));
      for (int s = 0; s < 2; ++s) {
        const int b = s ? TsS2Decay : TsS1Decay;
        const ImU32 col = s ? strB : strA;
        const float ky = s ? k1 : k0;
        knob(a, t, cv, b, X(x0, 0), ky, s ? i18n::N_("B decay") : i18n::N_("A decay"), c, col, ring, ref ? pctNote : i18n::N_("ring time of the string's fundamental"));
        knob(a, t, cv, b + 3, X(x0, 1), ky, C_("short label", "Damping"), c, col, {}, "how much faster the upper harmonics die");
        knob(a, t, cv, b + 4, X(x0, 2), ky, "Shape", c, col, {}, "how steeply the damping rises across the harmonics");
        knob(a, t, cv, b + 2, X(x0, 3), ky, "Offset", c, col, {}, "moves where the damping starts");
        toggleCell(a, t, cv, b + 1, X(x0, 4), ky, c, s ? "\xC2\xB1 B" : "\xC2\xB1 A", col, C_("flip", "Invert"));
        hintOver(a, cv, X(x0, 4) - c * 0.5f, ky, c, kKnob,
                 keycaps::fill(i18n::N_("Invert %s: the string's loop feeds back inverted (hollow, an octave down)   (click to switch · right-click for menu)"), {s ? "B" : "A"}));
      }
    }
    {
      const float x0 = next(3, "COMB", combCol, "between the strings");
      knob(a, t, cv, TsCombLevel, X(x0, 0), k0, "Level", c, combCol, {}, "how much of the comb is heard");
      knob(a, t, cv, TsCombFb, X(x0, 1), k0, "Fdbk", c, combCol, {}, "the comb's feedback");
      knob(a, t, cv, TsCombRatio, X(x0, 2), k0, "Ratio", c, combCol, combP, ref ? pctNote : i18n::N_("comb delay in periods of the note"));
      toggleCell(a, t, cv, TsCombLevelInv, X(x0, 0), k1, c, "\xC2\xB1", combCol, "Invert lvl");
      hintOver(a, cv, X(x0, 0) - c * 0.5f, k1, c, kKnob, i18n::tr("Comb level invert: the comb is mixed in with the opposite sign   (click to switch · right-click for menu)"));
      toggleCell(a, t, cv, TsCombFbInv, X(x0, 1), k1, c, "\xC2\xB1", combCol, "Invert fb");
      hintOver(a, cv, X(x0, 1) - c * 0.5f, k1, c, kKnob, i18n::tr("Comb feedback invert: the comb feeds back with the opposite sign   (click to switch · right-click for menu)"));
      comboCell(a, t, cv, TsS2Ratio, X(x0, 2), k1, c, "B tuning");
      hintOver(a, cv, X(x0, 2) - c * 0.5f, k1, c, kKnob, i18n::tr("String B ratio: B's pitch against A's   (click for the list · right-click for menu)"));
    }
    {
      const float x0 = next(4, "OUTPUT", outCol, "amp envelope below");
      knob(a, t, cv, TsMix, X(x0, 0), k0, "A / B", c, outCol, {}, "mix between string A and string B");
      knob(a, t, cv, TsStereo, X(x0, 1), k0, "Spread", c, outCol, {}, "spreads A and B across the stereo field");
      knob(a, t, cv, TsSaturation, X(x0, 2), k0, "Saturate", c, outCol, {}, "soft saturation at the output");
      knob(a, t, cv, TsLevel, X(x0, 3), k0, "Level", c, outCol, level, "output level");
      knob(a, t, cv, TsAmpA, X(x0, 0), k1, "Attack", c, outCol, ampA, "amp envelope attack");
      knob(a, t, cv, TsAmpD, X(x0, 1), k1, "Decay", c, outCol, ampD, "amp envelope decay");
      knob(a, t, cv, TsAmpS, X(x0, 2), k1, "Sustain", c, outCol, sus, "amp envelope sustain level");
      knob(a, t, cv, TsAmpR, X(x0, 3), k1, "Release", c, outCol, ampR, "amp envelope release");
    }
  }

  // ---- row 2: body bands, eight columns of (on, frequency, feedback)
  {
    constexpr float y = 228, h = kCapH + kCtl + 6 + rowK + 4;
    card(cv, kPad, y, kW - 2 * kPad, h, i18n::tr("BODY BANDS"), bandCol, i18n::tr("eight resonant bands after the strings"));
    const float bw = (kW - 2 * kPad - 2 * pad) / 8.0f, c = bw * 0.5f;
    for (int k = 0; k < kTsRes; ++k) {
      const float x0 = kPad + pad + bw * k;
      ImGui::PushID(k);
      const std::string n = keycaps::fill(i18n::N_("Band %s"), {std::to_string(k + 1)});
      lg::toggle(a, t, cv, TsResOn1 + k, x0 + 6, y + kCapH, bw - 12, kCtl, n.c_str(), bandCol);
      const float ky = y + kCapH + kCtl + 6;
      knob(a, t, cv, TsResFreq1 + k, x0 + c * 0.5f, ky, "Freq", c, bandCol, bandF, ref ? pctNote : i18n::N_("centre of the band"));
      knob(a, t, cv, TsResFb1 + k, x0 + c * 1.5f, ky, "Fdbk", c, bandCol, {}, "how long the band rings");
      ImGui::PopID();
    }
  }

  // ---- row 3: modulation slots
  {
    constexpr float y = 370, h = 182;
    card(cv, kPad, y, kW - 2 * kPad, h, i18n::tr("MODULATION"), modCol, i18n::tr("source, amount, negative, target"));
    const float sw = (kW - 2 * kPad - 2 * pad) / 8.0f;
    for (int k = 0; k < kTsMods; ++k) {
      const float x0 = kPad + pad + sw * k, w = sw - 12, xl = x0 + 6;
      ImGui::PushID(100 + k);
      const std::string n = std::to_string(k + 1);
      lg::text(cv, app().fontMono, lg::kFCap, xl, y + kCapH - 2, cv.c.textDim, n.c_str());
      k401fx::combo(a, t, cv, tsMod(k, TmSource), xl, y + kCapH + 12, w, kCtl);
      hintOver(a, cv, xl, y + kCapH + 12, w, kCtl, keycaps::fill(i18n::N_("Mod %s source   (click for the list · right-click for menu)"), {n}));
      const float ky = y + kCapH + 12 + kCtl + 6;
      lg::knob(a, t, cv, tsMod(k, TmAmount), xl + w * 0.3f, ky, 30, "Amount", w * 0.55f, modCol);
      lg::toggle(a, t, cv, tsMod(k, TmNegative), xl + w * 0.62f, ky + 2, w * 0.38f, kCtl, "Neg", modCol);
      hintOver(a, cv, xl + w * 0.62f, ky + 2, w * 0.38f, kCtl, keycaps::fill(i18n::N_("Mod %s negative: the source pushes the target down   (click to switch · right-click for menu)"), {n}));
      k401fx::combo(a, t, cv, tsMod(k, TmDest), xl, y + h - 10 - kCtl, w, kCtl);
      hintOver(a, cv, xl, y + h - 10 - kCtl, w, kCtl, keycaps::fill(i18n::N_("Mod %s target   (click for the list · right-click for menu)"), {n}));
      ImGui::PopID();
    }
  }

  // ---- row 4: free envelope + LFO 5 | Delay 8 | Chorus 4 | Reverb 4 (one knob row)
  {
    constexpr float y = 560, h = kCapH + rowK + 12;
    const float c = (kW - 2 * kPad - 3 * kGap - 8 * pad) / 21.0f;
    float cx0 = kPad;
    auto next = [&](int n, const char* title, ImU32 col) {
      const float x0 = cx0, cw = n * c + 2 * pad;
      card(cv, x0, y, cw, h, i18n::tr(title), col);
      cx0 += cw + kGap;
      return x0 + pad;
    };
    auto X = [&](float x0, int i) { return x0 + c * (i + 0.5f); };
    const float ky = y + kCapH + 4;
    {
      const float x0 = next(5, "FREE ENVELOPE", modCol);
      knob(a, t, cv, TsEgA, X(x0, 0), ky, "Attack", c, modCol, egA, "the modulation envelope's attack");
      knob(a, t, cv, TsEgD, X(x0, 1), ky, "Decay", c, modCol, ampD, "the modulation envelope's decay");
      knob(a, t, cv, TsEgS, X(x0, 2), ky, "Sustain", c, modCol, sus, "the modulation envelope's sustain");
      knob(a, t, cv, TsEgR, X(x0, 3), ky, "Release", c, modCol, egR, "the modulation envelope's release");
      knob(a, t, cv, TsLfoRate, X(x0, 4), ky, "LFO", c, modCol, lfo, "rate of the modulation LFO");
    }
    {
      const float x0 = next(8, "DELAY", fxCol);
      toggleCell(a, t, cv, TsDlyOn, X(x0, 0), ky, c, "On", fxCol, "Delay");
      knob(a, t, cv, TsDlyTime, X(x0, 1), ky, C_("duration", "Time"), c, fxCol, dlyT, ref ? pctNote : i18n::N_("delay time when Sync is Free"));
      comboCell(a, t, cv, TsDlySync, X(x0, 2), ky, c, "Sync");
      hintOver(a, cv, X(x0, 2) - c * 0.5f, ky, c, kKnob, i18n::tr("Delay sync: a note length, or Free to use Time   (click for the list · right-click for menu)"));
      knob(a, t, cv, TsDlyFb, X(x0, 3), ky, "Fdbk", c, fxCol, {}, "delay feedback");
      knob(a, t, cv, TsDlySpeed, X(x0, 4), ky, "Rate", c, fxCol, {}, "rate of the delay's wobble");
      knob(a, t, cv, TsDlyDepth, X(x0, 5), ky, C_("short label", "Depth"), c, fxCol, {}, "depth of the delay's wobble");
      knob(a, t, cv, TsDlyBlur, X(x0, 6), ky, "Blur", c, fxCol, {}, "smears the repeats");
      knob(a, t, cv, TsDlyWet, X(x0, 7), ky, "Wet", c, fxCol, {}, "delay level");
    }
    {
      const float x0 = next(4, "CHORUS", fxCol);
      toggleCell(a, t, cv, TsChoOn, X(x0, 0), ky, c, "On", fxCol, "Chorus");
      knob(a, t, cv, TsChoDepth, X(x0, 1), ky, C_("short label", "Depth"), c, fxCol, {}, "chorus depth");
      knob(a, t, cv, TsChoRate, X(x0, 2), ky, "Rate", c, fxCol, {}, "chorus rate");
      knob(a, t, cv, TsChoWet, X(x0, 3), ky, "Wet", c, fxCol, {}, "chorus level");
    }
    {
      const float x0 = next(4, "REVERB", fxCol);
      toggleCell(a, t, cv, TsRevOn, X(x0, 0), ky, c, "On", fxCol, "Reverb");
      knob(a, t, cv, TsRevDecay, X(x0, 1), ky, "Decay", c, fxCol, revT, ref ? pctNote : i18n::N_("reverb time"));
      knob(a, t, cv, TsRevColor, X(x0, 2), ky, "Tone", c, fxCol, {}, "darker to brighter");
      knob(a, t, cv, TsRevMix, X(x0, 3), ky, "Wet", c, fxCol, {}, "reverb level");
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models
