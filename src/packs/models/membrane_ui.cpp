// Gridline — "models" pack: the membrane drum model's cards (see membrane_ui.h).
#include "membrane_ui.h"
#include <cmath>
#include "drums.h"
#include "drums_voice.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::models::b21 {

using namespace dr;

namespace {

void modelValues(const PluginState& st, int base, float* p) {
  for (int k = 0; k < MdCount; ++k) p[k] = k401fx::pv(st, base + k);
}

// The reference engine's longest heard comb line (samples at 38 kHz) and its ring time (s).
int refLongest(const float* p) { return 512 - std::min(511, static_cast<int>(std::trunc(std::clamp(1.0 - p[MdSize], 0.0, 1.0) * 512.0))); }
double refRing(const float* p) {
  const double g = std::pow(std::clamp(static_cast<double>(p[MdMemDecay]), 0.0, 1.0), 0.3);
  const double tape = std::exp2(2.0 * p[MdPitch] - 1.0);
  if (g >= 0.999999) return 1e9;
  if (g <= 1e-6) return 0;
  return refLongest(p) / 38000.0 * 3.0 / -std::log10(g) / tape;
}

}  // namespace

std::string membraneReadout(const PluginState& st, int base, bool ref) {
  float p[MdCount];
  modelValues(st, base, p);
  if (!ref) return hzText(mdFundamental(p)) + "  \xC2\xB7  " + secText(mdRingSeconds(p));
  // Negative feedback: the longest line rings at half its loop rate, at the tape speed.
  const double f = 38000.0 / (2.0 * refLongest(p)) * std::exp2(2.0 * p[MdPitch] - 1.0);
  const double r = refRing(p);
  return "lowest " + hzText(f) + "  \xC2\xB7  " + (r > 600 ? std::string("rings on") : secText(r));
}

void drawMembraneModel(App& a, const PluginTarget& t, const Canvas& cv, const PluginState& st, int base, float x, float y, float w, bool ref) {
  constexpr float pad = 10, rowP = 76;
  const float c = (w - 7 * kGap - 16 * pad) / 14.0f;
  const ImU32 malCol = theme::litRole(theme::role::kSelect), memCol = theme::litRole(theme::role::kDraw);
  const ImU32 bandCol = theme::litRole(theme::role::kGraph), midCol = theme::litRole(theme::role::kLfo[0]);
  const ImU32 outCol = theme::litRole(theme::role::kSnap), velCol = theme::litRole(theme::role::kLfo[5]);
  float cx0 = x;
  // Card k spans n columns; returns the card's left edge and moves on.
  auto next = [&](int n, const char* title, ImU32 col, const char* right = nullptr) {
    const float x0 = cx0, cw = n * c + 2 * pad;
    card(cv, x0, y, cw, kModelH, title, col, right);
    cx0 += cw + kGap;
    return x0 + pad;
  };
  auto ky = [&](int row) { return y + kCapH + 4 + rowP * row; };
  auto col = [&](float x0, int i) { return x0 + c * (i + 0.5f); };
  auto P = [&](int k) { return base + k; };
  auto pct = [](double v) { return pctText(v); };
  auto db = [](double v) { return fmt("%+.1f dB", v); };
  float p[MdCount];
  modelValues(st, base, p);
  ImGui::PushID(base);

  // Mallet.
  {
    const float x0 = next(2, "MALLET", malCol);
    knob(a, t, cv, P(MdMalletAmp), col(x0, 0), ky(0), "Level", c, malCol, [](double v) { return fmt("%.0f dB", 80.0 * v - 80.0); },
         "strike level on an 80 dB scale");
    knob(a, t, cv, P(MdMalletDecay), col(x0, 1), ky(0), "Decay", c, malCol,
         [ref](double v) {
           const double q = (1.0 - v) * (1.0 - v);
           return secText(1.0 / ((q * q * 0.05 + 0.0001) * (ref ? 38000.0 : 44100.0)));
         },
         "how fast the strike dies away");
    knob(a, t, cv, P(MdMalletNoise), col(x0, 0), ky(1), "Noise", c, malCol, pct, "blend from a clean strike to a noise burst");
    knob(a, t, cv, P(MdMalletNoiseRp), col(x0, 1), ky(1), "Pattern", c, malCol, pct, "which noise the burst uses");
    const float bw = 2 * c - 8, by = ky(2) + kKnob * 0.5f - kCtl * 0.5f;
    lg::toggle(a, t, cv, P(MdMalletRetrig), x0 + 4, by, bw, kCtl, "Retrigger", malCol);
    hintOver(a, cv, x0 + 4, by, bw, kCtl,
             ref ? "Retrigger: each strike restarts the noise from the Pattern position, so every hit's noise is the same"
                 : "Retrigger: a second, softer strike follows the first");
  }
  // Membrane.
  {
    const float x0 = next(3, "MEMBRANE", memCol, ref ? "comb lines" : "modes");
    knob(a, t, cv, P(MdMemDecay), col(x0, 0), ky(0), "Decay", c, memCol,
         [ref, p](double v) {
           if (!ref) return secText(0.02 * std::exp2(v * 8.0));
           float q[MdCount];
           std::copy(p, p + MdCount, q);
           q[MdMemDecay] = static_cast<float>(v);
           const double r = refRing(q);
           return r > 600 ? std::string("on") : secText(r);
         },
         ref ? "ring time of the longest line (loop feedback)" : "ring time of the membrane's fundamental");
    knob(a, t, cv, P(MdMemCutoff), col(x0, 1), ky(0), "Cutoff", c, memCol, pct,
         ref ? "low pass inside every line: higher rings brighter" : "shortens the upper modes and dulls the strike");
    knob(a, t, cv, P(MdTension), col(x0, 0), ky(1), "Tension", c, memCol,
         [ref](double v) { return ref ? pctText(v) : fmt("%+.1f st", 36.0 * (v - 0.5)); },
         ref ? "how fast the gain pattern turns across the lines" : "raises the pitch; a loose skin starts sharp and settles");
    knob(a, t, cv, P(MdPhase), col(x0, 1), ky(1), "Phase", c, memCol, pct,
         ref ? "where the gain pattern starts across the lines" : "where the strike lands: weights the modes");
    knob(a, t, cv, P(MdMaterial), col(x0, 2), ky(1), "Material", c, memCol, pct,
         ref ? "shape of the gain pattern (soft to hard edges)" : "stretches the mode ratios toward metal");
    knob(a, t, cv, P(MdSize), col(x0, 2), ky(0), "Size", c, memCol,
         [ref](double v) { return ref ? fmt("%.0f", 512.0 - std::min(511.0, std::trunc((1.0 - v) * 512.0))) : pctText(v); },
         ref ? "length of the longest heard line in samples: sets the lowest pitch" : "bigger is lower");
    knob(a, t, cv, P(MdLowFreq), col(x0, 1), ky(2), "Low cut", c, bandCol, [](double v) { return v <= 0 ? std::string("off") : hzText(std::exp2(v * 11.0 + 2.0)); },
         "resonant high pass (0 = off)");
    knob(a, t, cv, P(MdLowReso), col(x0, 2), ky(2), "Low reso", c, bandCol, [ref](double v) { return fmt("Q %.1f", (ref ? 1.0 : 0.5) + 8.0 * v); }, "resonance of the low cut");
    knob(a, t, cv, P(MdShape), col(x0, 0), ky(2), "Shape", c, memCol,
         [ref](double v) { return ref ? fmt("%.0f lines", std::clamp(std::trunc(128.0 * v), 1.0, 128.0)) : pctText(v); },
         ref ? "how many lines ring (1 to 128)" : "morphs the membrane's modes toward a bar's");
  }
  // Sine.
  {
    const float x0 = next(1, "SINE", bandCol);
    knob(a, t, cv, P(MdSofFreq), col(x0, 0), ky(0), "Freq", c, bandCol, [](double v) { return hzText(std::exp2(v * 4.65 + 5.93)); }, "pitch of the extra sine");
    knob(a, t, cv, P(MdSofDecay), col(x0, 0), ky(1), "Decay", c, bandCol, pct, "how long the sine rings");
    knob(a, t, cv, P(MdSofLevel), col(x0, 0), ky(2), "Level", c, bandCol, [](double v) { return pctText(std::pow(v, 8.0)); },
         "level of the sine (a steep curve: most of it sits near the top)");
  }
  // Middle.
  {
    const float x0 = next(3, "MIDDLE", midCol);
    knob(a, t, cv, P(MdMidFreq), col(x0, 0), ky(0), "Freq", c, midCol, [](double v) { return hzText(std::exp2(v * 9.0 + 5.0)); }, "centre of the peak band");
    knob(a, t, cv, P(MdMidFreqMod), col(x0, 1), ky(0), "Freq mod", c, midCol, [](double v) { return fmt("%+.0f st", 32.0 * v - 16.0); },
         "how far the band's envelope moves its frequency");
    knob(a, t, cv, P(MdMidLevel), col(x0, 0), ky(1), "Level", c, midCol, [db](double v) { return db(32.0 * v - 16.0); }, "gain of the peak band");
    knob(a, t, cv, P(MdMidLevelMod), col(x0, 1), ky(1), "Level mod", c, midCol, [db](double v) { return db(48.0 * v - 24.0); },
         "how far the band's envelope moves its gain");
    knob(a, t, cv, P(MdMidRes), col(x0, 0), ky(2), "Reso", c, midCol, [](double v) { return fmt("%.1f oct", 4.0 * (1.0 - v) + 0.5); }, "width of the peak band");
    knob(a, t, cv, P(MdMidAttack), col(x0, 1), ky(2), "Attack", c, midCol, pct, "rise of the band's envelope");
    // Repeat: the envelope fires again 1 to 3 more times (a clap), as a column of four buttons.
    const float rx = x0 + 2 * c + 4, rw = c - 8;
    lg::text(cv, nullptr, lg::kFLabel, rx + (rw - lg::textW(cv, nullptr, lg::kFLabel, i18n::tr("Repeat"))) * 0.5f, ky(0) - 4, cv.c.textDim, i18n::tr("Repeat"));
    static const char* rep[4] = {"Off", "2x", "3x", "4x"};
    const int cur = lg::choiceOf(a, t, P(MdRetrig), 4, false);
    ImGui::PushID(P(MdRetrig) + 104729);
    // K-544 (design owner 12-17): one of four is one segmented control: a vertical track, the four cells joined inside it
    const float ty0 = ky(0) + 14, ty1 = ky(2) + kKnob + 14;
    const ImVec2 ta = cv.p(rx, ty0), tb = cv.p(rx + rw, ty1);
    dusk::segTrack(cv, ta, tb);
    const ParamId rpid = t.pid(P(MdRetrig));
    const auto rdesc = describeParam(a.doc.song(), rpid);
    const float ch = (tb.y - ta.y) / 4.0f;
    for (int i = 0; i < 4; ++i) {
      ImGui::PushID(i);
      const ImVec2 c0(ta.x, ta.y + ch * static_cast<float>(i)), c1(tb.x, ta.y + ch * static_cast<float>(i + 1));
      ImGui::SetCursorScreenPos(c0);
      const bool hit = ImGui::InvisibleButton("##rep", ImVec2(std::max(1.0f, c1.x - c0.x), std::max(1.0f, c1.y - c0.y)));
      pui::nameParamItem(rpid, i);
      if (i == 0) pui::devItemHere(rpid);
      if (rdesc) pui::paramMenuItem(a, rpid, *rdesc);
      const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
      if (hit && i != cur) a.doc.setParam(rpid, static_cast<double>(i), false);
      if (hov && rdesc) a.setHint(rdesc->name + ": " + i18n::tr(rep[i]));
      const ImVec2 f0(c0.x + cv.d(2.0f), c0.y + (i == 0 ? cv.d(2.0f) : cv.d(1.0f))), f1(c1.x - cv.d(2.0f), c1.y - (i == 3 ? cv.d(2.0f) : cv.d(1.0f)));
      const theme::FaceLook l = ui::face::segment(cv.dl, f0, f1, cv.d(3.0f), i == cur, hov, held, false, midCol, "membrane::repeat");
      ImGui::PushFont(i == cur ? app().fontBold : nullptr, cv.font(lg::kFBody));
      theme::centreText(cv.dl, ImGui::GetFont(), cv.font(lg::kFBody), f0, f1, l.text, i18n::tr(rep[i]));
      ImGui::PopFont();
      ImGui::PopID();
    }
    ImGui::PopID();
  }
  // High.
  {
    const float x0 = next(1, "HIGH", bandCol);
    knob(a, t, cv, P(MdHighFreq), col(x0, 0), ky(0), "Freq", c, bandCol, [](double v) { return hzText(std::exp2(v * 4.1 + 8.0)); }, "corner of the high shelf");
    knob(a, t, cv, P(MdHighLevel), col(x0, 0), ky(1), "Level", c, bandCol, [db](double v) { return db(36.0 * v - 18.0); }, "gain of the high shelf");
    knob(a, t, cv, P(MdHighRes), col(x0, 0), ky(2), "Reso", c, bandCol, pct, "resonance of the shelf's corner");
  }
  // Output.
  {
    const float x0 = next(1, "OUTPUT", outCol);
    knob(a, t, cv, P(MdHold), col(x0, 0), ky(0), "Hold", c, outCol, [](double v) { return secText(v * v * v * 3.0 + 0.001); },
         "the drum is gated off after this time");
    knob(a, t, cv, P(MdLofi), col(x0, 0), ky(1), "Lo-fi", c, outCol, pct, "coarser level steps");
    knob(a, t, cv, P(MdPitch), col(x0, 0), ky(2), "Pitch", c, outCol, [](double v) { return fmt("%+.1f st", (2.0 * v - 1.0) * 12.0); },
         ref ? "tape speed of the whole drum (the key does not transpose this engine)" : "transposes the drum (the key transposes it too)");
  }
  // Velocity: four routes (target, amount).
  {
    const float x0 = next(3, "VELOCITY", velCol, ref ? "value at full" : "added at full");
    const float rowV = (kModelH - kCapH - 4 - 12) / 4.0f;
    for (int r = 0; r < 4; ++r) {
      const float ry = y + kCapH + 4 + rowV * r;
      k401fx::combo(a, t, cv, P(MdVelSrc1 + r), x0, ry + 8, 2 * c - 4, kCtl);
      const int amt = P(MdVelAmt1 + r);
      const double v = k401fx::pv(st, amt);
      const std::string vs = ref ? pctText(v) : fmt("+%.0f%%", v * 100.0);
      lg::knob(a, t, cv, amt, col(x0, 2) + 2, ry, 28, vs.c_str(), c, velCol, [](double) { return std::string(); });
      if (ImGui::IsItemHovered())
        a.setHint(keycaps::fill(ref ? i18n::N_("Velocity %s amount: %s  \xC2\xB7  the target reaches this value at full velocity   (drag · double-click to reset · right-click for menu)")
                                     : i18n::N_("Velocity %s amount: %s  \xC2\xB7  added to the target at full velocity   (drag · double-click to reset · right-click for menu)"),
                                 {std::to_string(r + 1), vs}));
    }
  }
  ImGui::PopID();
}

}  // namespace gl::packs::models::b21
