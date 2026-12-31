// Gridline — Grain Scanner editor (gl.grainscan, approved Option B "sample first"): the title band with Load
// and URL; the sample across the top with the start point and the first grains drawn where they read the
// sample (each grain's window from the engine's attack / hold law, one grain every grain spacing, the read
// head moving by the wave spacing: gsTiming in metal.h, the engine's own laws); Grains beside Time, Effects
// beside Transients (one shared split), then the volume envelope across the width. Every colour comes from
// the theme. Grid: cards 12 px from the edges and 8 px apart, every card's knobs on one baseline.
#include <filesystem>
#include "../../app/App.h"
#include "../../app/UrlImportUi.h"
#include "../../core/I18n.h"
#include "../spacefx/hb2_row.h"
#include "../spacefx/k401fx_ui.h"
#include "../synths/synths_dusk_ui.h"
#include "metal_widgets.h"

namespace gl::packs::models::metal {

using namespace ui;

namespace {

constexpr float kW = 840, kH = 556;
constexpr float kSplit = 416;  // left cards' right edge; the right cards start at kSplit + 8

void commitPath(App& a, const PluginTarget& t, const std::string& p) {
  const PluginState* now = t.state(a.doc.song());
  if (!now) return;
  PluginState ns = *now;
  ns.data = p;
  setPluginState(a, t, ns, "load sample");
}

// The engine's grain time law (J-33): round(10 (e^(0.00786365 x) - 1)) ms; the attack is at least 1 ms.
double grainMs(double x) { return std::round(10.0 * (std::exp(0.00786365 * std::max(0.0, x)) - 1.0)); }
// The spacing law: s(x) / 256 of the grain length, s(x) = round(76.8 (e^(0.0023979 |x|) - 1)).
double spacingRatio(double x) { return std::round(76.8 * (std::exp(0.0023979 * std::fabs(x)) - 1.0)) / 256.0; }

std::string msOf(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f ms", v);
  return b;
}
std::string pctOf(double v, double full) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v / full * 100.0);
  return b;
}
std::string secs(double v) {
  char b[16];
  if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
  else std::snprintf(b, sizeof b, "%.2f s", v);
  return b;
}
std::string noteName(double v) {
  static const char* const kN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  const int n = std::clamp(static_cast<int>(std::lround(v)), 0, 127);
  char b[16];
  std::snprintf(b, sizeof b, "%s%d", kN[n % 12], n / 12 - 1);
  return b;
}

// B2: Load and URL on the plugin header row.
pui::HeaderParts grainScanHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  hb2::Row()
      .button(i18n::N_("Load"), i18n::N_("Load a sample to scan"),
              [](App& a, const PluginTarget& t) {
                const PluginTarget tt = t;
                openSampleDialog(a, i18n::tr("Load sample"), [&a, tt](const std::string& path) { commitPath(a, tt, path); });
              })
      .button(i18n::N_("URL"), i18n::N_("Import from URL: a web link's audio to scan"), [](App& a, const PluginTarget& t) { urlimportui::openForPlugin(a, t, 0); })
      .into(p);
  return p;
}
const pui::HeaderPartsReg kGrainScanHeader("gl.grainscan", grainScanHeader);

}  // namespace

void drawGrainScan(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  ImGui::PushID("gl.grainscan");
  // B2: under the plugin header Load and URL are on its row (grainScanHeader) and the band is left out; drawn
  // alone (a device chain card) the editor keeps its band with them.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.grainscan", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.grainscan");
  const ImU32 grainA = theme::litRole(theme::role::kPaint), grainB = theme::litRole(theme::role::kStamp);
  k401fx::titleBand(a, cv, "gl.grainscan", kW, hdr ? 0 : 152);
  if (!hdr) {
    const PluginTarget tt = t;
    if (dusk::button(cv, "##load", kW - 12 - 144, 9, 68, 24, "Load", false, i18n::tr("Load a sample to scan"), 11.0f))
      openSampleDialog(a, i18n::tr("Load sample"), [&a, tt](const std::string& p) { commitPath(a, tt, p); });
    if (dusk::button(cv, "##url", kW - 12 - 68, 9, 68, 24, "URL", false, i18n::tr("Import from URL: a web link's audio to scan"), 11.0f))
      urlimportui::openForPlugin(a, t, 0);
  }

  // ---- the sample (y 44..244) with the grains where they read it
  {
    const SamplePtr smp = sampleOf(st.data);
    const double dur = smp ? smp->seconds() : 0.0;
    const std::string nm = st.data.empty() ? std::string(i18n::tr("built-in phrase")) : std::filesystem::path(st.data).filename().string();
    char right[160];
    std::snprintf(right, sizeof right, "%s  \xC2\xB7  %.2f s", nm.c_str(), dur);
    const auto [w0, w1] = dusk::well(cv, 12, 44, kW - 24, 200);
    ImGui::PushFont(app().fontMono, cv.font(9.5f));
    const std::string fitR = theme::fitTextMiddle(right, cv.d(kW - 24 - 120));
    ImGui::PopFont();
    k401fx::heading(cv, 22, 53, kW - 44, "SAMPLE", fitR.c_str(), col);
    const ImVec2 q0(w0.x + cv.d(10.0f), w0.y + cv.d(28.0f)), q1(w1.x - cv.d(10.0f), w1.y - cv.d(26.0f));
    waveform(dl, smp.get(), q0, q1, theme::withAlpha(col, 0.85f));
    const float startN = std::clamp(prmf(st, GsStart, 0) / 4096.0f, 0.0f, 1.0f);
    const float sx = q0.x + (q1.x - q0.x) * startN;
    const GsTiming tm = gsTiming(prmf(st, GsAttack, 204), prmf(st, GsHold, 50), prmf(st, GsGrainSpace, 611), prmf(st, GsWaveSpace, 611), 48000.0);
    if (dur > 0) {
      const bool loop = prmi(st, GsLoop, 0) != 0;
      const float base = q1.y - cv.d(4.0f), top = q0.y + cv.d(6.0f);
      const float pxPerSec = (q1.x - q0.x) / static_cast<float>(dur);
      dl->PushClipRect(q0, q1, true);
      const double len = 2 * tm.attSec + tm.holdSec;
      for (int k = 0; k < 12; ++k) {
        double at = startN * dur + k * tm.stepSec;  // where grain k starts reading the sample
        if (loop) at = std::fmod(std::fmod(at, dur) + dur, dur);
        else if (at < 0 || at > dur) break;
        const float x0 = q0.x + static_cast<float>(at) * pxPerSec;
        const float x1 = x0 + static_cast<float>(tm.attSec) * pxPerSec, x2 = x1 + static_cast<float>(tm.holdSec) * pxPerSec;
        const float x3 = x0 + static_cast<float>(len) * pxPerSec;
        const ImVec2 pts[4] = {ImVec2(x0, base), ImVec2(x1, top), ImVec2(x2, top), ImVec2(x3, base)};
        dl->AddPolyline(pts, 4, theme::withAlpha(k & 1 ? grainB : grainA, k == 0 ? 1.0f : std::max(0.35f, 0.9f - 0.05f * k)), 0, cv.d(1.4f));
      }
      dl->PopClipRect();
    }
    dl->AddLine(ImVec2(sx, q0.y - cv.d(4.0f)), ImVec2(sx, q1.y + cv.d(2.0f)), C.hot, cv.d(1.6f));
    char cap[160];
    const double sp2 = tm.speed();
    char spd[24];
    if (std::fabs(sp2) < 0.005) std::snprintf(spd, sizeof spd, "%s", i18n::tr("held in place"));
    else std::snprintf(spd, sizeof spd, "x%.2f%s", std::fabs(sp2), sp2 < 0 ? i18n::tr(" backwards") : "");
    std::snprintf(cap, sizeof cap, "%.0f ms %s  \xC2\xB7  %.0f ms %s  \xC2\xB7  %s %.0f ms  \xC2\xB7  %s %s", tm.attSec * 1000.0, i18n::tr("attack"),
                  tm.holdSec * 1000.0, i18n::tr("hold"), i18n::tr("a grain every"), tm.spaceSec * 1000.0, i18n::tr("speed"), spd);
    k401fx::tag(cv, 22, 44 + 200 - 19, cap, C.textDim);
    ImGui::SetCursorScreenPos(w0);
    ImGui::InvisibleButton("##sample", ImVec2(std::max(1.0f, w1.x - w0.x), std::max(1.0f, w1.y - w0.y)));
    if (ImGui::IsItemHovered()) {
      const float f = std::clamp((ImGui::GetIO().MousePos.x - q0.x) / std::max(1.0f, q1.x - q0.x), 0.0f, 1.0f);
      char h[160];
      std::snprintf(h, sizeof h, "%.2f s (%.0f%%)   %s", f * dur, f * 100.0, i18n::tr("The grains read the sample from the start line on; drop a sample on the channel or use Load"));
      a.setHint(h);
    }
  }

  // ---- Grains (y 252..344) and Time
  constexpr float r1 = 252, r2 = 352, r3 = 452, ky = 26;  // card tops; knobs ky below the card top
  {
    k401fx::section(cv, 12, r1, kSplit - 12, 92, "GRAINS", col);
    const float x0 = 16, w = kSplit - 20;
    k401fx::knob(a, t, cv, GsAttack, k401fx::cellX(x0, w, 0, 4), r1 + ky, "Attack", col, 96, [](double v) { return msOf(std::max(1.0, grainMs(v))); });
    k401fx::knob(a, t, cv, GsHold, k401fx::cellX(x0, w, 1, 4), r1 + ky, "Hold", col, 96, [](double v) { return msOf(grainMs(v)); });
    k401fx::knob(a, t, cv, GsGrainSpace, k401fx::cellX(x0, w, 2, 4), r1 + ky, "Grain spacing", col, 96, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "x%.2f", spacingRatio(v));
      return std::string(b);
    });
    k401fx::knob(a, t, cv, GsWaveSpace, k401fx::cellX(x0, w, 3, 4), r1 + ky, "Wave spacing", col, 96, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%sx%.2f", v < 0 ? "-" : "", spacingRatio(v));
      return std::string(b);
    });
  }
  {
    const float x = kSplit + 8, w = kW - 12 - x;
    k401fx::section(cv, x, r1, w, 92, "TIME", col);
    auto cx = [&](int i) { return k401fx::cellX(x + 4, w - 8, i, 5); };
    k401fx::cellToggle(a, t, cv, GsLoop, cx(0), r1 + ky, 72, "Loop", col);
    k401fx::cellToggle(a, t, cv, GsTempoLock, cx(1), r1 + ky, 72, "Tempo", col);
    k401fx::knob(a, t, cv, GsStart, cx(2), r1 + ky, C_("start position", "Start"), col, 78, [](double v) { return pctOf(v, 4096.0); });
    k401fx::cellToggle(a, t, cv, GsHoldOn, cx(3), r1 + ky, 72, "Freeze", col);
    k401fx::comboCell(a, t, cv, GsTrigger, cx(4), r1 + ky, 70, "Key to");  // K-544: a group gap (8 px+) from the Freeze switch
  }

  // ---- Effects (y 352..444) and Transients
  {
    k401fx::section(cv, 12, r2, kSplit - 12, 92, "EFFECTS", col);
    const float x0 = 16, w = kSplit - 20;
    auto cx = [&](int i) { return k401fx::cellX(x0, w, i, 5); };
    k401fx::knob(a, t, cv, GsStereo, cx(0), r2 + ky, i18n::N_("Stereo"), col, 78, [](double v) { return pctOf(v, 64.0); });
    k401fx::knob(a, t, cv, GsFxDepth, cx(1), r2 + ky, "Depth", col, 78, [](double v) { return pctOf(v, 384.0); });
    k401fx::knob(a, t, cv, GsFxSpeed, cx(2), r2 + ky, "Speed", col, 78, [](double v) { return pctOf(v - 4.0, 196.0); });
    k401fx::knob(a, t, cv, GsRandom, cx(3), r2 + ky, "Random", col, 78, [](double v) { return pctOf(v, 256.0); });
    k401fx::knob(a, t, cv, GsVolume, cx(4), r2 + ky, "Volume", col, 78, k401fx::pct);
  }
  {
    const float x = kSplit + 8, w = kW - 12 - x;
    k401fx::section(cv, x, r2, w, 92, "TRANSIENTS", col);
    k401fx::knob(a, t, cv, GsTransHold, k401fx::cellX(x + 4, w - 8, 0, 5), r2 + ky, "Hold", col, 78, [](double v) { return pctOf(v, 500.0); });
    static const char* const kSrc[3] = {"Auto", "Slices", "Markers"};
    const float sx0 = k401fx::cellX(x + 4, w - 8, 1, 5) - 39, sx1 = x + w - 12;
    // K-535: kept for FL projects. Transients are always found automatically (Gridline samples carry no slices
    // or markers), so the switch draws in grey: it still switches and stores its value.
    const char* const kSrcTr[3] = {i18n::tr(kSrc[0]), i18n::tr(kSrc[1]), i18n::tr(kSrc[2])};
    const float sy = r2 + ky + k401fx::kKnob * 0.5f - 11;
    synths::duskx::segSwitchTone(a, t, cv, GsTransSource, sx0, sy, sx1 - sx0, 22, kSrcTr, 3, C.textFaint, 10.5f);
    if (ImGui::IsMouseHoveringRect(cv.p(sx0, sy), cv.p(sx1, sy + 22)))
      a.setHint(i18n::tr("Kept for FL projects: transients are always found automatically, so this switch does not change the sound"));
    ImGui::PushFont(nullptr, cv.font(9.8f));
    const char* lbl = i18n::tr("Transient source");
    const float lw = ::gl::ui::TextSizeExact(lbl).x;
    cv.dl->AddText(ImVec2(cv.p((sx0 + sx1) * 0.5f, 0).x - lw * 0.5f, cv.p(0, r2 + ky + k401fx::kKnob + 3.0f).y), C.textDim, lbl);
    ImGui::PopFont();
  }

  // ---- Volume envelope (y 452..544)
  {
    k401fx::section(cv, 12, r3, kW - 24, 92, "VOLUME ENVELOPE", col);
    const float x0 = 16, w = kW - 32;
    auto cx = [&](int i) { return k401fx::cellX(x0, w, i, 7); };
    {  // K-542: the envelope's own on/off is the section's power switch, centred in its knob cell on the knob row's line
      dusk::OnOffOpts o;
      o.accent = col, o.name = "Envelope";
      dusk::onOff(a, t, cv, GsEnvOn, cx(0) - 11, r3 + ky + k401fx::kKnob * 0.5f - 11, 22, 22, "", o);
    }
    k401fx::knob(a, t, cv, GsEnvAttack, cx(1), r3 + ky, "Attack", col, 100, secs);
    k401fx::knob(a, t, cv, GsEnvHold, cx(2), r3 + ky, "Hold", col, 100, secs);
    k401fx::knob(a, t, cv, GsEnvDecay, cx(3), r3 + ky, "Decay", col, 100, secs);
    k401fx::knob(a, t, cv, GsEnvSustain, cx(4), r3 + ky, "Sustain", col, 100, k401fx::pct);
    k401fx::knob(a, t, cv, GsEnvRelease, cx(5), r3 + ky, "Release", col, 100, secs);
    dusk::lg::valueBar(a, t, cv, GsRoot, cx(6) - 50, r3 + ky + k401fx::kKnob * 0.5f - 11, 100, 22, "Root", col, noteName);
  }
  dusk::end(cv);
  ImGui::PopID();
}

bool loadGrainScanAudio(App& a, const PluginTarget& t, const std::string& path) {
  commitPath(a, t, path);
  return true;
}

}  // namespace gl::packs::models::metal
