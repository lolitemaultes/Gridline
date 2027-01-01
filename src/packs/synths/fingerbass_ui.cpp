// Gridline — "synths" pack: Finger Bass editor (gl.fingerbass), 600 × 310 design (the channel window width).
//   title band;
//   the tone stack's real response: the engine's 5.2 kHz pickup roll-off, its 20 Hz DC filter and the three
//     bands it sets from the knobs (low shelf 90 Hz, mid peak 700 Hz, high shelf 2.8 kHz, each ±12 dB around
//     the knob's centre), computed from the same filter coefficients at the engine's sample rate; a handle per
//     band moves its knob;
//   the three tone knobs, reading out the gain the engine applies.
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <string>
#include "../../app/App.h"
#include "../../app/DuskRowsUi.h"
#include "../../engine/Dsp.h"
#include "va.h"
#include "va_ui.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::synths::va {

namespace {

constexpr float kW = 600, kH = 310;
constexpr const char* kType = "gl.fingerbass";

double knobDb(double v) { return (std::clamp(v, 0.0, 1.0) - 0.5) * 24.0; }  // as fingerbass_dsp.cpp configure()

std::string fmtDb(double v) {
  char b[24];
  const double db = knobDb(v);
  std::snprintf(b, sizeof b, "%+.1f dB", std::fabs(db) < 0.05 ? 0.0 : db);
  return b;
}

}  // namespace

void drawFingerBassEditor(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID(kType);
  const dusk::Canvas cv = dusk::begin(width, kW, kH);
  const auto& C = cv.c;
  const ImU32 col = duskx::familyColour(kType);
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  auto pv = [&](int k) { return k < static_cast<int>(st.params.size()) ? static_cast<double>(st.params[static_cast<size_t>(k)]) : 0.5; };

  duskx::titleBand(a, cv, kType, 0, 0, kW);

  // ---- tone stack response (y 44..196)
  duskr::section(cv, 12, 44, 576, 152, "TONE STACK", col, "low 90 Hz  \xC2\xB7  mid 700 Hz  \xC2\xB7  high 2.8 kHz");
  {
    auto [w0, w1] = dusk::well(cv, 22, 70, 556, 116);
    dsp::Biquad eq[3];
    eq[0].set(dsp::Biquad::LowShelf, sr, 90.0, 0.7, knobDb(pv(BbBass)));
    eq[1].set(dsp::Biquad::Peak, sr, 700.0, 0.8, knobDb(pv(BbMid)));
    eq[2].set(dsp::Biquad::HighShelf, sr, 2800.0, 0.7, knobDb(pv(BbTreble)));
    const double aLp = std::exp(-dsp::kTwoPi * gl::clampSafe(5200.0, 1.0, sr * 0.49) / sr);  // dsp::OnePole::setFreq
    const double rDc = std::exp(-dsp::kTwoPi * 20.0 / sr);                               // dsp::DcBlock::setFreq
    auto magDb = [&](double hz) {
      const double w = dsp::kTwoPi * std::min(hz, sr * 0.49) / sr;
      const std::complex<double> z1 = std::polar(1.0, -w);
      double m = std::abs((1.0 - aLp) / (1.0 - aLp * z1)) * std::abs((1.0 - z1) / (1.0 - rDc * z1));
      for (const auto& b : eq) m *= b.magnitude(hz, sr);
      return 20.0 * std::log10(std::max(m, 1e-6));
    };
    const float padL = 34.0f, padR = 10.0f, padT = 10.0f, padB = 18.0f;
    const float gx0 = w0.x + cv.d(padL), gx1 = w1.x - cv.d(padR), gy0 = w0.y + cv.d(padT), gy1 = w1.y - cv.d(padB);
    auto fx = [&](double hz) { return gx0 + static_cast<float>(std::log(hz / 20.0) / std::log(1000.0)) * (gx1 - gx0); };
    auto dy = [&](double db) { return gy0 + static_cast<float>((18.0 - std::clamp(db, -18.0, 18.0)) / 36.0) * (gy1 - gy0); };
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    static const double kDb[5] = {12, 6, 0, -6, -12};
    static const char* kDbL[5] = {"+12", "+6", "0", "-6", "-12"};
    for (int i = 0; i < 5; ++i) {
      const float y = dy(kDb[i]);
      cv.dl->AddLine(ImVec2(gx0, y), ImVec2(gx1, y), i == 2 ? C.gridLine : C.gridSub, 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kDbL[i]);
      cv.dl->AddText(ImVec2(gx0 - cv.d(6.0f) - ts.x, y - ts.y * 0.5f), C.textDim, kDbL[i]);
    }
    static const double kHz[3] = {100.0, 1000.0, 10000.0};
    static const char* kHzL[3] = {"100", "1k", "10k"};
    for (int i = 0; i < 3; ++i) {
      const float x = fx(kHz[i]);
      cv.dl->AddLine(ImVec2(x, gy0), ImVec2(x, gy1), C.gridSub, 1.0f);
      const ImVec2 ts = ui::TextSizeExact(kHzL[i]);
      cv.dl->AddText(ImVec2(x - ts.x * 0.5f, gy1 + cv.d(3.0f)), C.textDim, kHzL[i]);
    }
    ImGui::PopFont();
    constexpr int N = 160;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / N);
      pts[i] = ImVec2(fx(hz), dy(magDb(hz)));
    }
    cv.dl->PushClipRect(w0, w1, true);
    dusk::fillUnder(cv.dl, pts, N + 1, dy(0.0), col, 0.20f, 0.04f);
    dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.8f), C.dark);
    cv.dl->PopClipRect();
    // One handle per band, on the curve at the band's frequency: drag it up or down for that knob.
    static const double kBandHz[3] = {90.0, 700.0, 2800.0};
    static const int kBandP[3] = {BbBass, BbMid, BbTreble};
    static const char* kIds[3] = {"##hbass", "##hmid", "##htreble"};
    static const char* kHints[3] = {"Bass: the low shelf at 90 Hz", "Mid: the peak at 700 Hz", "Treble: the high shelf at 2.8 kHz"};
    for (int k = 0; k < 3; ++k) {
      duskr::pointDrag(a, t, cv, kIds[k], ImVec2(fx(kBandHz[k]), dy(magDb(kBandHz[k]))), kBandP[k], gy1 - gy0, col, kHints[k]);
      if (a11ytree::collecting()) {  // K-475 A8c: a band's handle, named by its band (the hint's name), its knob's value shown
        std::string nm = i18n::tr(kHints[k]);
        if (const size_t c = nm.find(':'); c != std::string::npos) nm.resize(c);
        const ParamId pid = t.pid(kBandP[k]);
        const auto d = describeParam(a.doc.song(), pid);
        const auto v = getParam(a.doc.song(), pid);
        a11ytree::nodeFor(ImGui::GetID(kIds[k]), a11y::Role::Slider, nm, d && v ? d->format(*v) : std::string());
      }
    }
  }

  // ---- the three tone knobs (y 204..298), one column each
  duskr::section(cv, 12, 204, 576, 94, "", 0);
  const duskr::Grid g{22, 556, 8, 3};
  static const int kKnobP[3] = {BbBass, BbMid, BbTreble};
  static const char* kNames[3] = {"Bass", "Mid", "Treble"};
  for (int k = 0; k < 3; ++k) dusk::tintKnob(a, t, cv, kKnobP[k], g.centre(k), 214, 40, kNames[k], g.colW(), col, false, fmtDb);

  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::synths::va
