// Gridline — "spectral" pack: Pitch Shifter editor (gl.pitch), 760 x 378 design, three pages.
//   title band (wordmark, tagline; the engine on the right);
//   page tabs: Shift, Grains, Delay; the pitch pad stays on the left of every page (pitch across, formant up, or
//   grain length up for the Music engine), the page's cards on the right:
//     Shift: Pitch (pitch, fine, formant or duration, the classic engine's method) and Output (output, mix, latency).
//     Grains: the engine's own grain or correction controls with stereo detune, and pitch detection.
//     Delay: the delay mode cells, time or steps with tempo sync, feedback.
// Controls an engine does not read are veiled with the reason.
// Grid: cards 12 px from the edges and 8 px apart; knob rows 26 px under a card's top, switch rows at +86.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "../../app/A11yTree.h"  // K-475 A8g
#include "../../app/GsfLive.h"
#include "../../app/App.h"
#include "../../engine/Program.h"
#include "../spacefx/hb2_row.h"
#include "../spacefx/k401fx_ui.h"
#include "spectral.h"
#include "../../core/ClampSafe.h"
#include "../../core/KeyCaps.h"

namespace gl::packs::spectral {

void editorPitchK401(App& a, const PluginTarget& t, float width);

namespace {

using namespace k401fx;

constexpr float kW = 760.0f, kH = 378.0f;
constexpr const char* kType = "gl.pitch";
constexpr float kTop = 78, kPadW = 288, kRx = kPad + kPadW + kGap, kRw = kW - kPad - kRx;
constexpr float kC1 = 78, kC1h = 148, kC2 = kC1 + kC1h + kGap, kC2h = kTop + kPadW - kC2;

float telemetry(App& a, const PluginTarget& t, int slot) {
  if (t.isChannel()) return 0.0f;
  std::shared_ptr<EffectRuntime> rt = a.builder.effectRuntime(t.owner, t.slot);
  const auto* fx = rt ? dynamic_cast<const SpectralFx*>(rt->fx.get()) : nullptr;
  return fx ? fx->tel.v[slot].load(std::memory_order_relaxed) : 0.0f;
}

std::string st(double v) {
  char b[24];
  std::snprintf(b, sizeof b, std::fabs(v - std::round(v)) < 0.005 ? "%+.0f st" : "%+.2f st", v);
  return b;
}
std::string ct(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+.0f ct", v);
  return b;
}

// B2: the engine on the plugin header row, the pages in its strip.
const char* const kPageNames[3] = {"Shift", "Grains", "Delay"};
pui::HeaderParts pitchHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  hb2::Row().choice(a, t, PsEngine, i18n::N_("Engine"), i18n::N_("Engine: classic, voice, music or hi-fi")).into(p);
  p.pages.assign(kPageNames, kPageNames + 3);
  return p;
}
const pui::HeaderPartsReg kPitchHeader(kType, pitchHeader);

}  // namespace

void editorPitchK401(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState s0 = *sp;
  const int engine = std::clamp(iv(s0, PsEngine), 0, 3);
  const bool classic = engine == kPsClassic, voice = engine == kPsVoice, music = engine == kPsMusic, hifi = engine == kPsHifi;
  const bool spectral = iv(s0, PsMode) == 1;
  const bool formantOn = voice || (classic && spectral);
  int& page = pui::editorPage(t);  // per person view state, shared with the header's page tabs
  ImGui::PushID(kType);
  // B2: under the plugin header the engine is on its row and the pages in its strip (pitchHeader): the band and
  // the page row are left out. Drawn alone (a device chain card) the editor keeps both.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, kType, !hdr);
  const Canvas cv = dusk::begin(width, kW, kH, hdr ? kTop - 4 : 0.0f);
  const auto& C = cv.c;
  const ImU32 col = theme::litRole(theme::role::kGraph), colG = theme::litRole(theme::role::kLfo[1]), colD = theme::litRole(theme::role::kLfo[3]),
              colOut = theme::litRole(theme::role::kStamp);

  titleBand(a, cv, kType, kW, hdr ? 0 : 380);
  if (!hdr) {
    static const char* kEngines[4] = {"Classic", "Voice", "Music", "Hi-fi"};
    dusk::segSwitch(a, t, cv, PsEngine, kW - kPad - 300, 9, 300, kRowH, kEngines, 4);
    tag(cv, kW - kPad - 308, 15, "ENGINE", C.textDim, 1, true);
  }
  page = std::clamp(page, 0, 2);
  if (!hdr) pageTabs(a, cv, "pages", kPageNames, 3, page, kPad, 44, col);

  // ---- the pitch pad (every page)
  {
    const int yParam = music ? PsDuration : PsFormant;
    const bool yLive = music || formantOn;
    auto [w0, w1] = dusk::well(cv, kPad, kTop, kPadW, kPadW);
    char right[48];
    const double pitch = pv(s0, PsPitch) + pv(s0, PsFine) / 100.0;
    if (music) std::snprintf(right, sizeof right, "%s \xC2\xB7 %.0f ms", st(pitch).c_str(), pv(s0, PsDuration, 60));
    else std::snprintf(right, sizeof right, "%s \xC2\xB7 %s", st(pitch).c_str(), yLive ? st(pv(s0, PsFormant)).c_str() : "--");
    heading(cv, kPad + 10, kTop + 8, kPadW - 20, music ? "PITCH \xC2\xB7 GRAIN" : "PITCH \xC2\xB7 FORMANT", right, col);
    const ImVec2 g0(w0.x + cv.d(14.0f), w0.y + cv.d(26.0f)), g1(w1.x - cv.d(14.0f), w1.y - cv.d(22.0f));
    const auto yd = describeParam(a.doc.song(), t.pid(yParam));
    const double y0 = yd ? yd->min : -12, y1 = yd ? yd->max : 12;
    auto X = [&](double v) { return g0.x + static_cast<float>((v + 24) / 48) * (g1.x - g0.x); };
    auto Y = [&](double v) { return g0.y + static_cast<float>((y1 - v) / (y1 - y0)) * (g1.y - g0.y); };
    for (int k = -21; k <= 21; k += 3) cv.dl->AddLine(ImVec2(X(k), g0.y), ImVec2(X(k), g1.y), k % 12 == 0 ? C.gridLine : C.gridSub, 1.0f);
    for (int g = 0; g <= 4; ++g) cv.dl->AddLine(ImVec2(g0.x, Y(y0 + (y1 - y0) * g / 4.0)), ImVec2(g1.x, Y(y0 + (y1 - y0) * g / 4.0)), g == 2 && !music ? C.gridLine : C.gridSub, 1.0f);
    ImGui::PushFont(app().fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(g0.x, g1.y + cv.d(5.0f)), C.textDim, "-24");
    cv.dl->AddText(ImVec2(X(0) - ui::TextSizeExact("0").x * 0.5f, g1.y + cv.d(5.0f)), C.textDim, "0");
    cv.dl->AddText(ImVec2(g1.x - ui::TextSizeExact("+24 st").x, g1.y + cv.d(5.0f)), C.textDim, "+24 st");
    ImGui::PopFont();
    const ImVec2 dot(X(pitch), Y(pv(s0, yParam)));
    const ImU32 dc = yLive ? col : theme::withAlpha(col, 0.8f);
    cv.dl->AddLine(ImVec2(dot.x, g0.y), ImVec2(dot.x, g1.y), theme::withAlpha(dc, 0.55f), 1.0f);
    if (yLive) cv.dl->AddLine(ImVec2(g0.x, dot.y), ImVec2(g1.x, dot.y), theme::withAlpha(dc, 0.55f), 1.0f);
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##pad", ImVec2(g1.x - g0.x, g1.y - g0.y));
    gsf::live::item("xyPad");  // K-482 H1: the X/Y pad
    a11ytree::node(a11y::Role::Image, i18n::tr("X/Y pad"));  // K-475 A8g: pointer edits
    if (ImGui::IsItemActive()) {
      const ImGuiIO& io = ImGui::GetIO();
      double nx = std::clamp((io.MousePos.x - g0.x) / (g1.x - g0.x) * 48.0 - 24.0, -24.0, 24.0);
      const double ny = gl::clampSafe(y1 - (io.MousePos.y - g0.y) / (g1.y - g0.y) * (y1 - y0), y0, y1);
      if (!io.KeyShift) nx = std::round(nx);
      PluginState ns = s0;
      ns.params[PsPitch] = static_cast<float>(nx);
      if (!io.KeyShift) ns.params[PsFine] = 0;
      if (yLive) ns.params[static_cast<size_t>(yParam)] = static_cast<float>(ny);
      setPluginState(a, t, ns, music ? "pitch / grain length" : "pitch / formant", 0x5053585900000000ull ^ t.key());
    }
    if (ImGui::IsItemDeactivated()) a.doc.endGesture();
    const bool act = ImGui::IsItemActive();
    if (ImGui::IsItemHovered() || act)
      a.setHint(!yLive ? i18n::N_("Drag: pitch across (Shift: no semitone snap); this engine keeps no formant control")
                : music ? i18n::N_("Drag: pitch across, grain length up (Shift: no semitone snap)")
                        : i18n::N_("Drag: pitch across, formant up (Shift: no semitone snap)"));
    dusk::glowDot(cv.dl, dot, cv.d(act ? 6.5f : 5.5f), dc, C.dark);
    if (voice) {
      const float det = telemetry(a, t, TvDetected);
      if (det > 0) {
        static const char* kN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        const int m = static_cast<int>(std::lround(det));
        char nb[32];
        std::snprintf(nb, sizeof nb, "input %s%d", kN[((m % 12) + 12) % 12], m / 12 - 1);
        tag(cv, kPad + kPadW - 12, kTop + kPadW - 16, nb, C.textDim, 1);
      }
    }
  }

  if (page == 0) {
    // ---- Pitch card
    section(cv, kRx, kC1, kRw, kC1h, "PITCH", col);
    {
      const float kx = kRx + 8, kw = kRw - 16;
      knob(a, t, cv, PsPitch, cellX(kx, kw, 0, 3), kC1 + 26, "Pitch", col, kw / 3, st);
      knob(a, t, cv, PsFine, cellX(kx, kw, 1, 3), kC1 + 26, "Fine", col, kw / 3, ct);
      if (music) {
        knob(a, t, cv, PsDuration, cellX(kx, kw, 2, 3), kC1 + 26, "Grain", col, kw / 3, [](double v) { return ms(v); });
      } else {
        ImGui::BeginDisabled(!formantOn);
        knob(a, t, cv, PsFormant, cellX(kx, kw, 2, 3), kC1 + 26, "Formant", col, kw / 3, st);
        ImGui::EndDisabled();
        if (!formantOn) veil(cv, cellX(kx, kw, 2, 3) - kw / 6, kC1 + 24, kw / 3, 60, "");
      }
      const float hw = (kRw - 24 - kGap) * 0.5f;
      if (classic) {
        static const char* kModes[2] = {"Fast", "Spectral"};
        dusk::segSwitch(a, t, cv, PsMode, kRx + 12, kC1 + 86, hw, kRowH, kModes, 2);
        ImGui::BeginDisabled(!spectral);
        dusk::togglePill(a, t, cv, PsPreserve, kRx + 12 + hw + kGap, kC1 + 86, hw, kRowH, "Keep formants", false);  // K-542: worded face
        ImGui::EndDisabled();
        if (!spectral) veil(cv, kRx + 12 + hw + kGap, kC1 + 86, hw, kRowH, "");
      }
      static const char* kNotes[4] = {"Classic: a delay-line or spectral shifter; the echo follows it", "Voice: pitch-synchronous, formants held by correction",
                                      "Music: a grain cloud for any material", "Hi-fi: spectral stretch and resampling, in tune to the cent"};
      tag(cv, kRx + kRw * 0.5f, kC1 + (classic ? 120.0f : 100.0f), kNotes[engine], C.textDim, 0);
    }
    // ---- Output card
    section(cv, kRx, kC2, kRw, kC2h, "OUTPUT", colOut);
    {
      const float kx = kRx + 8, kw = kRw - 16;
      knob(a, t, cv, PsOutput, cellX(kx, kw, 0, 2), kC2 + 26, "Output", colOut, kw / 2);
      knob(a, t, cv, PsMix, cellX(kx, kw, 1, 2), kC2 + 26, "Mix", colOut, kw / 2, pct);
      char b[64];
      const float lat = telemetry(a, t, TvLatency);
      if (t.isChannel()) std::snprintf(b, sizeof b, "latency: shown while the effect runs on a mixer track");
      else std::snprintf(b, sizeof b, "latency %.0f samples (%.1f ms, compensated)", lat, lat / std::max(1.0, a.engine.sampleRate()) * 1000.0);
      tag(cv, kRx + 12, kC2 + kC2h - 22, b, C.textDim);
    }
  } else if (page == 1) {
    // ---- Grains card: the engine's own controls and stereo detune
    section(cv, kRx, kC1, kRw, kC1h, classic ? "WINDOW" : voice ? "CORRECTION" : music ? "GRAINS" : "GRAINS \xC2\xB7 NOT USED BY HI-FI", colG);
    {
      const float kx = kRx + 8, kw = kRw - 16;
      if (music) {
        knobRow(a, t, cv,
                {{PsDuration, "Length", [](double v) { return ms(v); }}, {PsDensity, "Density", {}}, {PsJitter, "Jitter", pct}, {PsRand, "Randomize", pct},
                 {PsDetune, "Detune", ct}},
                kx, kC1 + 26, kw, colG);
      } else if (voice) {
        knobRow(a, t, cv, {{PsCorrection, "Correction", pct}, {PsDetune, "Detune", ct}}, kx, kC1 + 26, kw, colG);
        tag(cv, kRx + kRw * 0.5f, kC1 + 100, "Correction 100%: formants stay put as the pitch moves", C.textDim, 0);
      } else if (classic) {
        ImGui::BeginDisabled(spectral);
        knob(a, t, cv, PsGrain, cellX(kx, kw, 0, 2), kC1 + 26, "Window", colG, kw / 2, [](double v) { return ms(v); });
        ImGui::EndDisabled();
        if (spectral) veil(cv, cellX(kx, kw, 0, 2) - kw / 4, kC1 + 24, kw / 2, 60, "");
        knob(a, t, cv, PsDetune, cellX(kx, kw, 1, 2), kC1 + 26, "Detune", colG, kw / 2, ct);
        tag(cv, kRx + kRw * 0.5f, kC1 + 100, spectral ? "The spectral method has a fixed window" : "Longer windows: smoother, more echo-like", C.textDim, 0);
      } else {
        tag(cv, kRx + kRw * 0.5f, kC1 + 60, "The Hi-fi engine has no grain controls", C.textDim, 0);
      }
    }
    // ---- Detection card (Voice)
    section(cv, kRx, kC2, kRw, kC2h, "PITCH DETECTION", colG, voice ? nullptr : "Voice engine only");
    {
      const float kx = kRx + 8, kw = kRw - 16;
      ImGui::BeginDisabled(!voice);
      comboCell(a, t, cv, PsAnalysis, cellX(kx, kw, 0, 3), kC2 + 26, 120, "Analysis");
      comboCell(a, t, cv, PsPitchMode, cellX(kx, kw, 1, 3), kC2 + 26, 120, "Pitch mode");
      comboCell(a, t, cv, PsDetector, cellX(kx, kw, 2, 3), kC2 + 26, 120, "Detector");
      ImGui::EndDisabled();
      if (!voice) veil(cv, kRx + 6, kC2 + 24, kRw - 12, kC2h - 30, "");
    }
  } else {
    // ---- Delay
    const bool sync = bv(s0, PsDelaySync);
    section(cv, kRx, kC1, kRw, kC1h, "DELAY MODE", colD, classic ? "classic: echo after the shifter" : nullptr);
    {
      static const char* kModes[4] = {"Off", "Post shift", "Pre shift", "No shift"};
      ImGui::BeginDisabled(classic);
      dusk::segSwitch(a, t, cv, PsDelayMode, kRx + 12, kC1 + 30, kRw - 24, 26, kModes, 4, 11.0f);
      ImGui::EndDisabled();
      if (classic) veil(cv, kRx + 12, kC1 + 30, kRw - 24, 26, "");
      static const char* kHints[4] = {"Off: no echo", "Post shift: echoes after the shifter, shifting again on every repeat", "Pre shift: echoes before the shifter",
                                      "No shift: echoes of the unshifted input, mixed with the shifted signal"};
      const int dm = std::clamp(iv(s0, PsDelayMode), 0, 3);
      tag(cv, kRx + kRw * 0.5f, kC1 + 74, classic ? "The classic engine always echoes after the shifter, feeding back into it" : kHints[dm], C.textDim, 0);
      ImGui::BeginDisabled(classic);
      dusk::togglePill(a, t, cv, PsDelaySync, kRx + 12, kC1 + 104, 180, kRowH, "Tempo sync (steps)");
      ImGui::EndDisabled();
      if (classic) veil(cv, kRx + 12, kC1 + 104, 180, kRowH, "");
    }
    section(cv, kRx, kC2, kRw, kC2h, "TIME \xC2\xB7 FEEDBACK", colD);
    {
      const float kx = kRx + 8, kw = kRw - 16;
      if (sync && !classic)
        knob(a, t, cv, PsDelaySteps, cellX(kx, kw, 0, 2), kC2 + 26, "Steps", colD, kw / 2, [](double v) {
          char b[24];
          std::snprintf(b, sizeof b, "%.0f / 16", std::round(v));
          return std::string(b);
        });
      else knob(a, t, cv, PsDelay, cellX(kx, kw, 0, 2), kC2 + 26, "Delay", colD, kw / 2, [](double v) { return ms(v); });
      knob(a, t, cv, PsFeedback, cellX(kx, kw, 1, 2), kC2 + 26, "Feedback", colD, kw / 2, pct);
      if (hifi) tag(cv, kRx + kRw * 0.5f, kC2 + kC2h - 22, "Hi-fi: the echo follows the delay mode", C.textDim, 0);
    }
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::spectral
