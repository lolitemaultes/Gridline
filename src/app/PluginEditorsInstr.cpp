// Gridline — instrument editors, reference-representative layouts (J-2):
// Trio Synth, Keys, Drum Pads, Slicer, Multisampler. Each editor places its
// controls on the reference form's own grid (form pixels, see the layout
// tables in each function) through the instrument skin (InstrumentSkin.h),
// with a per-plugin palette taken from the reference colour roles.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include "UrlImportUi.h"
#include "../core/I18n.h"
#include "../core/PluginBrand.h"
#include "../core/PluginParams.h"
#include "DuskGridUi.h"
#include "KeyGlide.h"
#include "KeyLight.h"
#include "PluginEditorsB2.h"
#include "PluginEditorsCommon.h"
#include "../core/Platform.h"

namespace gl {

bool drawInstrumentEditorJ2(App& a, const PluginTarget& t, float width);
bool drawDrumRackEditorJ2(App& a, const PluginTarget& t, float width);
bool drawPadsEditorJ2(App& a, const PluginTarget& t, float width);      // PluginEditorsInstrPads.cpp
bool drawSlicerEditorJ2(App& a, const PluginTarget& t, float width);    // PluginEditorsInstrSlicer.cpp
bool drawMultiEditorJ2(App& a, const PluginTarget& t, float width);     // PluginEditorsInstrMulti.cpp

namespace {

using namespace pp;

// Opens the file dialog for an audio file; `ok` receives the chosen path.
void chooseSample(App& a, const char* title, const std::string& current, std::function<void(const std::string&)> ok) {
  a.fileDialog = {};
  a.fileDialog.open = true;
  a.fileDialog.title = title;
  const char* home = gl::platform::homeEnv();
  a.fileDialog.dir = current.empty() || current.rfind("builtin:", 0) == 0 ? (home ? home : ".") : std::filesystem::path(current).parent_path().string();
  a.fileDialog.exts = audioFileExtensions();
  a.fileDialog.onOk = std::move(ok);
}

// ============================================================================ Tercet (K-401 Option B: Dusk Grid Visual-First)
// 760 x 588 Dusk Grid layout preserving all 48 parameters:
//   Top bar: HQ + Classic/Reference model + live output meter
//   Upper band: Composite Output scope & harmonic bars (Noise, Ph Rand, Volume, Custom Wave, Voices, Glide)
//               + 3 side-by-side Oscillator cards (Osc 1/2/3: Invert, Shape, live Wave, Level/Coarse/Fine/Pan/St Phs/St Det)
//   Routing ribbon: Osc 2 -> 1 mod + Osc 3 mode + live signal-flow summary
//   Lower band: Interactive Filter curve card + Interactive Amp ADSR card + LFO card
constexpr float kTercetW = 760.0f, kTercetH = 588.0f;

float tercetWaveSample(int shape, float ph) {
  ph -= std::floor(ph);
  switch (shape) {
    case 0: return std::sin(ph * 6.2831853f);
    case 1: return ph < 0.25f ? ph * 4.0f : ph < 0.75f ? 2.0f - ph * 4.0f : ph * 4.0f - 4.0f;
    case 2: return 2.0f * ph - 1.0f;
    case 3: return ph < 0.5f ? 0.88f : -0.88f;
    case 4: return std::sin(ph * 137.3f) * std::cos(ph * 59.7f);
    case 5: return ph < 0.464f ? -1.0f + 2.0f * (1.0f - std::exp(-14.0f * ph / 0.464f)) : ph < 0.833f ? 0.92f : -0.92f;
    case 6: return ph < 0.25f ? 0.88f : -0.88f;
    case 7: return std::sin(ph * 6.2831853f) * (0.62f + 0.38f * std::sin(ph * 18.849556f)) * 0.95f;
    default: return std::sin(ph * 6.2831853f);
  }
}

void drawTercetOscWave(const dusk::Canvas& cv, ImVec2 p0, ImVec2 p1, int shape, bool inv, float stPhase, float stDet, ImU32 col) {
  const float w = p1.x - p0.x, h = p1.y - p0.y;
  const float padX = cv.d(5.0f), midY = (p0.y + p1.y) * 0.5f, amp = h * 0.36f;
  dusk::dashedLine(cv.dl, ImVec2(p0.x + padX, midY), ImVec2(p1.x - padX, midY), cv.c.gridLine, cv.d(2.5f), cv.d(3.5f));
  const float sign = inv ? -1.0f : 1.0f;
  constexpr int N = 72;
  ImVec2 pts[N + 1];
  // Stereo companion ghost trace when stereo phase or detune is active
  if (std::fabs(stPhase) > 0.005f || std::fabs(stDet) > 0.5f) {
    const float detRatio = std::pow(2.0f, stDet / 1200.0f);
    for (int i = 0; i <= N; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(N);
      const float v = sign * tercetWaveSample(shape, u * 2.0f * detRatio + stPhase);
      pts[i] = ImVec2(p0.x + padX + u * (w - padX * 2.0f), midY - v * amp);
    }
    cv.dl->AddPolyline(pts, N + 1, theme::withAlpha(col, 0.32f), 0, cv.d(1.1f));
  }
  for (int i = 0; i <= N; ++i) {
    const float u = static_cast<float>(i) / static_cast<float>(N);
    const float v = sign * tercetWaveSample(shape, u * 2.0f);
    pts[i] = ImVec2(p0.x + padX + u * (w - padX * 2.0f), midY - v * amp);
  }
  dusk::fillUnder(cv.dl, pts, N + 1, midY, col, 0.22f, 0.0f, p0.y + cv.d(4.0f));
  dusk::glowPoly(cv.dl, pts, N + 1, col, cv.d(1.55f), cv.c.dark);
}

void editorTrio(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, kTercetW, kTercetH, 38);
  const auto& C = cv.c;
  const double sr = a.engine.sampleRate();

  // ---- Top Mode & Quality Strip (y=8, h=30)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 10, 8, 740, 30);
    dusk::caption(cv, 20, 18, 340, "OSCILLATOR QUALITY");
  }
  if (b2ed::items(t)) {
    dusk::togglePill(a, t, cv, SynHQ, 498, 12, 58, 22, "HQ", true, C.led);
    static const char* kModels[2] = {"Classic", "Reference"};
    dusk::segSwitch(a, t, cv, SynModel, 564, 12, 146, 22, kModels, 2, 10.0f);
    const float outDb = dusk::tapPeakDb(t.tap(a));
    dusk::meterBar(cv, 722, 13, 10, 20, outDb, false, 48.0f);  // the instrument's output (the tap is mono)
  }
  if (b2ed::inStrip()) return;

  // ---- Top Stage Band (y=46, h=284): Composite Output (224w) + 3 Osc Cards (164w each)
  const int shapeP[3] = {SynOsc1Shape, SynOsc2Shape, SynOsc3Shape};
  const int levelP[3] = {SynOsc1Level, SynOsc2Level, SynOsc3Level};
  const int coarseP[3] = {SynOsc1Coarse, SynOsc2Coarse, SynOsc3Coarse};
  const int fineP[3] = {SynOsc1Fine, SynOsc2Fine, SynOsc3Fine};
  const ImU32 oscCol[3] = {C.hot, C.mod, C.led};
  const int osc2Mod = std::clamp(ed::ival(st, SynOsc2Mod), 0, 4);
  const int osc3Mode = std::clamp(ed::ival(st, SynOsc3Mode), 0, 4);

  // Left Hero Card: COMPOSITE OUTPUT
  dusk::card(cv, 10, 46, 224, 284, true);
  dusk::caption(cv, 20, 54, 204, "COMPOSITE OUTPUT");
  // Composite waveform: two cycles of oscillator 1 drawn from the oscillator settings (shape, level,
  // pitch ratio, invert, modulation modes); an approximation of the mix, not the audio itself.
  constexpr int kWaveN = 96;
  float compWave[kWaveN + 1];
  {
    auto [wp0, wp1] = dusk::well(cv, 20, 71, 204, 82);
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padX = cv.d(6.0f), midY = (wp0.y + wp1.y) * 0.5f;
    dusk::dashedLine(cv.dl, ImVec2(wp0.x + padX, midY), ImVec2(wp1.x - padX, midY), C.gridLine, cv.d(2.5f), cv.d(3.5f));
    const int sh[3] = {ed::ival(st, SynOsc1Shape, 2), ed::ival(st, SynOsc2Shape, 3), ed::ival(st, SynOsc3Shape, 2)};
    const float lv[3] = {ed::val(st, SynOsc1Level, 0.8f), ed::val(st, SynOsc2Level, 0.4f), ed::val(st, SynOsc3Level, 0.0f)};
    const float sgn[3] = {ed::bval(st, SynOsc1Invert) ? -1.0f : 1.0f, ed::bval(st, SynOsc2Invert) ? -1.0f : 1.0f,
                          ed::bval(st, SynOsc3Invert) ? -1.0f : 1.0f};
    const float rat[3] = {1.0f, std::pow(2.0f, (ed::val(st, SynOsc2Coarse, -12.0f) - ed::val(st, SynOsc1Coarse)) / 12.0f),
                          std::pow(2.0f, (ed::val(st, SynOsc3Coarse, 7.0f) - ed::val(st, SynOsc1Coarse)) / 12.0f)};
    const float noise = ed::val(st, SynNoise);
    float peak = 0.25f;
    for (int i = 0; i <= kWaveN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kWaveN);
      const float ph1 = u * 2.0f;
      const float ph2 = ph1 * std::clamp(rat[1], 0.25f, 4.0f);
      const float ph3 = ph1 * std::clamp(rat[2], 0.25f, 4.0f);
      const float o2 = sgn[1] * tercetWaveSample(sh[1], ph2) * lv[1];
      const float o3 = sgn[2] * tercetWaveSample(sh[2], ph3) * lv[2];
      float p1 = ph1;
      if (osc2Mod == 2 || osc2Mod == 3) p1 += o2 * 0.45f;
      if (osc3Mode == 3 || osc3Mode == 4) p1 += o3 * 0.45f;
      if (osc2Mod == 4) p1 = std::fmod(ph1 * std::max(1.0f, rat[1]), 1.0f);
      float o1 = sgn[0] * tercetWaveSample(sh[0], p1) * lv[0];
      if (osc2Mod == 1) o1 *= (0.35f + o2);
      float mix = o1 + (osc2Mod == 0 ? o2 : 0.0f);
      if (osc3Mode == 0) mix += o3;
      else if (osc3Mode == 1) mix *= (0.5f + 0.5f * o3);
      else if (osc3Mode == 2) mix *= o3;
      if (noise > 0.001f) mix += noise * 0.35f * std::sin(u * 293.0f) * std::cos(u * 131.0f);
      compWave[i] = mix;
      peak = std::max(peak, std::fabs(mix));
    }
    ImVec2 pts[kWaveN + 1];
    for (int i = 0; i <= kWaveN; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(kWaveN);
      compWave[i] /= peak;
      pts[i] = ImVec2(wp0.x + padX + u * (ww - padX * 2.0f), midY - compWave[i] * (wh * 0.39f));
    }
    dusk::fillUnder(cv.dl, pts, kWaveN + 1, midY, C.hot, 0.26f, 0.0f, wp0.y + cv.d(4.0f));
    dusk::glowPoly(cv.dl, pts, kWaveN + 1, C.hot, cv.d(1.6f), C.dark);
  }
  // Harmonic Spectrum Bars Well (24 harmonics computed from composite wave)
  {
    auto [hp0, hp1] = dusk::well(cv, 20, 159, 204, 34);
    const float pad = cv.d(5.0f), iw = (hp1.x - hp0.x) - pad * 2.0f, ih = (hp1.y - hp0.y) - cv.d(6.0f);
    constexpr int kBars = 24;
    float mags[kBars];
    float maxM = 1e-4f;
    for (int h = 0; h < kBars; ++h) {
      double re = 0.0, im = 0.0;
      const double freq = static_cast<double>(h + 1) * 2.0;  // 2 cycles in buffer
      for (int i = 0; i < kWaveN; ++i) {
        const double ang = 6.28318530718 * freq * i / kWaveN;
        re += compWave[i] * std::cos(ang);
        im -= compWave[i] * std::sin(ang);
      }
      mags[h] = static_cast<float>(std::hypot(re, im));
      maxM = std::max(maxM, mags[h]);
    }
    const float step = iw / static_cast<float>(kBars);
    const float bw = std::max(cv.d(2.0f), step - cv.d(2.2f));
    for (int h = 0; h < kBars; ++h) {
      const float norm = std::sqrt(std::clamp(mags[h] / maxM, 0.0f, 1.0f));
      const float bh = std::max(cv.d(2.5f), norm * ih);
      const float bx = hp0.x + pad + step * static_cast<float>(h);
      const ImU32 bc = h < 4 ? C.hot : C.mod;
      cv.dl->AddRectFilled(ImVec2(bx, hp1.y - cv.d(3.0f) - bh), ImVec2(bx + bw, hp1.y - cv.d(3.0f)), theme::withAlpha(bc, 0.85f), cv.d(1.0f));
    }
  }
  // Noise, Ph Rand, Volume knobs
  dusk::knob(a, t, cv, SynNoise, 52, 202, 26, "Noise", 64);
  dusk::knob(a, t, cv, SynPhaseRand, 122, 202, 26, "Ph Rand", 64);
  dusk::knob(a, t, cv, SynVolume, 192, 202, 26, "Volume", 64, C.hot, true);
  // Custom Wave clickable sample loader field
  {
    const ImVec2 cp0 = cv.p(20, 266), cp1 = cv.p(196, 288);
    ImGui::SetCursorScreenPos(cp0);
    if (ImGui::InvisibleButton("##cwave_btn", cv.sz(176, 22)) && t.isChannel()) {
      const PluginTarget tt = t;
      chooseSample(a, "Custom wave sample", st.data, [&a, tt](const std::string& p) { urlimportui::loadPluginSample(a, tt, p); });
    }
    const bool hov = ImGui::IsItemHovered();
    if (hov) a.setHint("Custom-wave oscillators play one cycle of this sample (click to load)");
    const bool anyCustom = ed::ival(st, SynOsc1Shape) == 7 || ed::ival(st, SynOsc2Shape) == 7 || ed::ival(st, SynOsc3Shape) == 7;
    cv.dl->AddRectFilled(cp0, cp1, hov ? theme::mix(C.fieldBg, C.raisedTop, 0.30f) : C.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(cp0, cp1, hov || anyCustom ? C.onBorder : C.fieldBorder, cv.d(3.0f), 0, 1.0f);
    const std::string nm = st.data.empty() ? "Load sample..." : std::filesystem::path(st.data).filename().string();
    ImGui::PushFont(nullptr, cv.font(10.0f));
    const float ty = theme::textTop(ImGui::GetFont(), cv.font(10.0f), cp0.y, cp1.y - cp0.y);
    cv.dl->AddText(ImVec2(cp0.x + cv.d(7.0f), ty), C.textDim, "Custom Wave");
    const float rightX = cp0.x + cv.d(84.0f);
    theme::textEllipsis(cv.dl, ImGui::GetFont(), cv.font(10.0f), ImVec2(rightX, ty), (cp1.x - cv.d(7.0f)) - rightX,
                        anyCustom || !st.data.empty() ? C.mod : C.textFaint, nm.c_str());
    ImGui::PopFont();
    // Import from URL beside the field (K-443), same height, on the card's right edge.
    const ImVec2 up0 = cv.p(202, 266), up1 = cv.p(224, 288);
    ImGui::SetCursorScreenPos(up0);
    if (ImGui::InvisibleButton("##cwurl", cv.sz(22, 22)) && t.isChannel()) urlimportui::openForPlugin(a, t, 0);
    const bool uhov = ImGui::IsItemHovered();
    if (uhov) a.setHint("Import from URL: a web link's audio as the custom wave");
    cv.dl->AddRectFilled(up0, up1, uhov ? theme::mix(C.fieldBg, C.raisedTop, 0.30f) : C.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(up0, up1, uhov ? C.onBorder : C.fieldBorder, cv.d(3.0f), 0, 1.0f);
    ui::drawIconFitC(cv.dl, ui::Icon::Download, ImVec2((up0.x + up1.x) * 0.5f, (up0.y + up1.y) * 0.5f), cv.sz(11, 11), C.textDim);
  }
  // Voices & Glide value bars
  dusk::valueBar(a, t, cv, SynVoices, 20, 296, 98, 22, "Voices", C.hot,
                 [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });
  dusk::valueBar(a, t, cv, SynGlide, 126, 296, 98, 22, "Glide", C.hot);

  // Right 3 Oscillator Cards (Osc 1, Osc 2, Osc 3)
  static const char* kOscNames[3] = {"Osc 1", "Osc 2", "Osc 3"};
  static const char* kModNames[5] = {"Off", "Ring", "FM", "PM", "Sync"};
  static const char* kOsc3Names[5] = {"Normal", "AM", "Ring", "FM", "PM"};
  for (int i = 0; i < 3; ++i) {
    ImGui::PushID(i + 100);
    const float ox = 242.0f + static_cast<float>(i) * 172.0f;
    const float oy = 46.0f, ow = 164.0f, oh = 284.0f;
    const float lvl = ed::val(st, levelP[i]);
    const bool oscOn = lvl > 0.001f || (i == 1 && osc2Mod > 0) || (i == 2 && osc3Mode > 0);
    dusk::card(cv, ox, oy, ow, oh);
    dusk::cardTitle(cv, ox + 10, oy + 9, kOscNames[i], oscOn, true, oscCol[i]);
    dusk::togglePill(a, t, cv, SynOsc1Invert + i, ox + ow - 48, oy + 7, 38, 20, "Inv", false);
    dusk::comboField(a, t, cv, shapeP[i], ox + 10, oy + 33, ow - 20, 21, nullptr, oscCol[i]);
    auto [op0, op1] = dusk::well(cv, ox + 10, oy + 60, ow - 20, 46);
    drawTercetOscWave(cv, op0, op1, ed::ival(st, shapeP[i]), ed::bval(st, SynOsc1Invert + i), ed::val(st, SynOsc1Phase + i),
                      ed::val(st, SynOsc1Detune + i), oscCol[i]);
    const float c3 = (ow - 12.0f) / 3.0f;
    const float cx0 = ox + 6.0f + c3 * 0.5f;
    auto fmtSt = [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+d st", static_cast<int>(std::lround(v)));
      return std::string(b);
    };
    auto fmtCt = [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "%+d ct", static_cast<int>(std::lround(v)));
      return std::string(b);
    };
    dusk::knob(a, t, cv, levelP[i], cx0, oy + 114, 26, "Level", c3, oscCol[i]);
    dusk::knob(a, t, cv, coarseP[i], cx0 + c3, oy + 114, 26, "Coarse", c3, 0, false, fmtSt);
    dusk::knob(a, t, cv, fineP[i], cx0 + c3 * 2.0f, oy + 114, 26, "Fine", c3, 0, false, fmtCt);
    dusk::knob(a, t, cv, SynOsc1Pan + i, cx0, oy + 184, 26, "Pan", c3);
    dusk::knob(a, t, cv, SynOsc1Phase + i, cx0 + c3, oy + 184, 26, "St Phs", c3);
    dusk::knob(a, t, cv, SynOsc1Detune + i, cx0 + c3 * 2.0f, oy + 184, 26, "St Det", c3, 0, false, fmtCt);
    // Role footer
    char roleBuf[48];
    if (i == 0) std::snprintf(roleBuf, sizeof roleBuf, osc2Mod == 4 ? "Carrier / Synced" : "Carrier / Stereo");
    else if (i == 1) {
      if (osc2Mod > 0) std::snprintf(roleBuf, sizeof roleBuf, "Modulates Osc 1 (%s)", kModNames[osc2Mod]);
      else std::snprintf(roleBuf, sizeof roleBuf, "Stereo Layer");
    } else {
      if (osc3Mode > 0) std::snprintf(roleBuf, sizeof roleBuf, "Osc 3 %s Mod", kOsc3Names[osc3Mode]);
      else std::snprintf(roleBuf, sizeof roleBuf, "Sub / Harmonic Layer");
    }
    ImGui::PushFont(nullptr, cv.font(9.5f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.5f), cv.p(ox + 8, oy + 256), cv.p(ox + ow - 8, oy + 274), C.textFaint, roleBuf);
    ImGui::PopFont();
    ImGui::PopID();
  }

  // ---- Middle Signal-Flow Routing Ribbon (y=338, h=34)
  dusk::card(cv, 10, 338, 740, 34);
  dusk::caption(cv, 20, 349, 64, "ROUTING");
  dusk::comboField(a, t, cv, SynOsc2Mod, 84, 344, 152, 22, "Osc 2 " "\xE2\x86\x92" " 1", C.hot);
  dusk::comboField(a, t, cv, SynOsc3Mode, 246, 344, 160, 22, "Osc 3 Mode", C.text);
  {
    static const char* kFltShort[5] = {"LP12", "LP24", "BP", "HP", "Notch"};
    const int ftype = std::clamp(ed::ival(st, SynFilterType), 0, 4);
    char flow[96];
    std::snprintf(flow, sizeof flow, "Osc 1+2+3 + Noise  \xE2\x86\x92  Filter (%s)  \xE2\x86\x92  Amp Env  \xE2\x86\x92  Out", kFltShort[ftype]);
    ImGui::PushFont(nullptr, cv.font(9.5f));
    const ImVec2 fsz = ui::TextSizeExact(flow);
    cv.dl->AddText(ImVec2(cv.p(740, 349).x - fsz.x, cv.p(0, 349).y), C.textDim, flow);
    ImGui::PopFont();
  }

  // ---- Bottom Visual Stage (y=380, h=198): Filter (320) | Amp Envelope (236) | LFO (168)
  // Card 1: Filter
  dusk::card(cv, 10, 380, 320, 198);
  dusk::cardTitle(cv, 20, 389, "Filter", true, false);
  dusk::comboField(a, t, cv, SynFilterType, 84, 386, 130, 22);
  dusk::valueBar(a, t, cv, SynKeyTrack, 222, 386, 98, 22, "Key", C.hot);
  {
    const auto fwell = dusk::well(cv, 20, 414, 300, 82);
    const ImVec2 fp0 = fwell.first, fp1 = fwell.second;
    const float fw = fp1.x - fp0.x, fh = fp1.y - fp0.y;
    const float pad = cv.d(5.0f);
    for (float u : {0.22f, 0.50f, 0.78f})
      dusk::dashedLine(cv.dl, ImVec2(fp0.x + fw * u, fp0.y + pad), ImVec2(fp0.x + fw * u, fp1.y - pad), C.gridSub, cv.d(2.0f), cv.d(4.0f));
    const float y0db = fp0.y + fh * 0.42f;
    dusk::dashedLine(cv.dl, ImVec2(fp0.x + pad, y0db), ImVec2(fp1.x - pad, y0db), C.gridLine, cv.d(2.5f), cv.d(3.5f));

    const int ftype = std::clamp(ed::ival(st, SynFilterType), 0, 4);
    const double cutoff = std::clamp(static_cast<double>(ed::val(st, SynCutoff, 6000.0f)), 30.0, 20000.0);
    const double reso = std::clamp(static_cast<double>(ed::val(st, SynResonance, 0.2f)), 0.0, 1.0) * (ed::ival(st, SynFilterType) == 1 ? 0.7 : 1.0);
    const double fenv = ed::val(st, SynFilterEnv, 0.3f);
    const int svfMode = ftype <= 1 ? 0 : ftype - 1;
    const double slopeMul = ftype == 1 ? 2.0 : 1.0;

    auto dbToY = [&](double db) {
      return std::clamp(y0db - static_cast<float>(std::clamp(db, -28.0, 14.0)) * (fh * 0.54f / 28.0f), fp0.y + cv.d(3.0f), fp1.y - cv.d(3.0f));
    };
    constexpr int N = 80;
    ImVec2 pts[N + 1];
    // Ghost envelope-modulated cutoff curve when Filter Env is non-zero
    if (std::fabs(fenv) > 0.02) {
      const double envCut = std::clamp(cutoff * std::pow(2.0, fenv * 6.0), 30.0, 20000.0);  // the envelope's peak (Generators.cpp)
      for (int i = 0; i <= N; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(N);
        const double hz = 20.0 * std::pow(1000.0, u);
        const double db = ed::svfResponseDb(svfMode, envCut, reso, hz, sr) * slopeMul;
        pts[i] = ImVec2(fp0.x + pad + static_cast<float>(u) * (fw - pad * 2.0f), dbToY(db));
      }
      cv.dl->AddPolyline(pts, N + 1, theme::withAlpha(C.mod, 0.45f), 0, cv.d(1.1f));
    }
    for (int i = 0; i <= N; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(N);
      const double hz = 20.0 * std::pow(1000.0, u);
      const double db = ed::svfResponseDb(svfMode, cutoff, reso, hz, sr) * slopeMul;
      pts[i] = ImVec2(fp0.x + pad + static_cast<float>(u) * (fw - pad * 2.0f), dbToY(db));
    }
    dusk::fillUnder(cv.dl, pts, N + 1, fp1.y - cv.d(2.0f), C.hot, 0.28f, 0.0f, fp0.y + cv.d(4.0f));
    dusk::glowPoly(cv.dl, pts, N + 1, C.hot, cv.d(1.7f), C.dark);
    const float fcU = static_cast<float>(std::clamp(std::log(cutoff / 20.0) / std::log(1000.0), 0.0, 1.0));
    const ImVec2 node(fp0.x + pad + fcU * (fw - pad * 2.0f), dbToY(ed::svfResponseDb(svfMode, cutoff, reso, cutoff, sr) * slopeMul));
    cv.dl->AddCircleFilled(node, cv.d(3.6f), C.wellBg, 16);
    cv.dl->AddCircle(node, cv.d(3.6f), C.hot, 16, cv.d(1.8f));

    dusk::graphDrag(a, t, "##tercet_flt", fp0, fp1, SynCutoff, SynResonance, "Filter: drag sideways for the cutoff, up and down for the resonance");
  }
  dusk::knob(a, t, cv, SynCutoff, 44, 506, 28, "Cutoff", 58, C.hot, true);
  dusk::knob(a, t, cv, SynResonance, 106, 506, 28, "Reso", 58);
  dusk::knob(a, t, cv, SynFilterEnv, 168, 506, 28, "Env Amt", 58);
  dusk::knob(a, t, cv, SynFilterDecay, 230, 506, 28, "Decay", 58);
  dusk::knob(a, t, cv, SynVelCutoff, 292, 506, 28, "Vel Cut", 58);

  // Card 2: Amp Envelope
  dusk::card(cv, 338, 380, 236, 198);
  dusk::cardTitle(cv, 348, 389, "Amp Envelope", true, false);
  {
    auto [ep0, ep1] = dusk::well(cv, 348, 414, 216, 82);
    const float ew = ep1.x - ep0.x, eh = ep1.y - ep0.y;
    const float pad = cv.d(6.0f), bot = ep1.y - pad, top = ep0.y + cv.d(8.0f), uw = ew - pad * 2.0f;
    dusk::dashedLine(cv.dl, ImVec2(ep0.x + pad, bot), ImVec2(ep1.x - pad, bot), C.gridLine, cv.d(2.5f), cv.d(3.5f));
    const double at = ed::val(st, SynAttack, 0.005f), dc = ed::val(st, SynDecay, 0.3f), su = ed::val(st, SynSustain, 0.7f),
                 re = ed::val(st, SynRelease, 0.25f);
    auto tNorm = [](double sec) { return static_cast<float>(std::log10(1.0 + sec * 40.0) / std::log10(201.0)); };
    const float ax = std::max(0.03f, tNorm(at) * 0.28f), dx = std::max(0.04f, tNorm(dc) * 0.30f),
                rx = std::max(0.04f, tNorm(re) * 0.30f);
    const float span = std::max(1.0f, ax + dx + 0.24f + rx);
    const float x0 = ep0.x + pad;
    const float xa = x0 + uw * (ax / span);
    const float xd = xa + uw * (dx / span);
    const float xs = xd + uw * (0.24f / span);
    const float xr = std::min(ep1.x - pad, xs + uw * (rx / span));
    const float ys = bot - (bot - top) * static_cast<float>(std::clamp(su, 0.0, 1.0));
    ImVec2 pts[5] = {ImVec2(x0, bot), ImVec2(xa, top), ImVec2(xd, ys), ImVec2(xs, ys), ImVec2(xr, bot)};
    dusk::fillUnder(cv.dl, pts, 5, bot, C.hot, 0.24f, 0.0f, top);
    dusk::glowPoly(cv.dl, pts, 5, C.hot, cv.d(1.7f), C.dark);
    for (int i = 1; i <= 3; ++i) {
      cv.dl->AddCircleFilled(pts[i], cv.d(3.2f), C.wellBg, 16);
      cv.dl->AddCircle(pts[i], cv.d(3.2f), C.hot, 16, cv.d(1.6f));
    }
    ImGui::SetCursorScreenPos(ep0);
    ImGui::InvisibleButton("##tercet_env", ImVec2(ew, eh));
    if (ImGui::IsItemHovered()) a.setHint("Amp ADSR envelope · adjust Attack, Decay, Sustain and Release below");
  }
  dusk::knob(a, t, cv, SynAttack, 375, 506, 28, "Attack", 54);
  dusk::knob(a, t, cv, SynDecay, 429, 506, 28, "Decay", 54);
  dusk::knob(a, t, cv, SynSustain, 483, 506, 28, "Sustain", 54);
  dusk::knob(a, t, cv, SynRelease, 537, 506, 28, "Release", 54);

  // Card 3: LFO
  const int lfoTgt = std::clamp(ed::ival(st, SynLfoTarget), 0, 4);
  const int lfoShp = std::clamp(ed::ival(st, SynLfoShape), 0, 4);
  const float lfoAmt = ed::val(st, SynLfoAmount, 0.2f);
  dusk::card(cv, 582, 380, 168, 198);
  dusk::cardTitle(cv, 592, 389, "LFO", lfoTgt != 0, true, C.mod);
  dusk::comboField(a, t, cv, SynLfoTarget, 648, 386, 92, 22, nullptr, C.mod);
  {
    auto [lp0, lp1] = dusk::well(cv, 592, 414, 148, 52);
    const float lw = lp1.x - lp0.x, lh = lp1.y - lp0.y;
    const float pad = cv.d(5.0f), midY = (lp0.y + lp1.y) * 0.5f, amp = lh * 0.36f * (0.28f + 0.72f * lfoAmt);
    dusk::dashedLine(cv.dl, ImVec2(lp0.x + pad, midY), ImVec2(lp1.x - pad, midY), C.gridLine, cv.d(2.5f), cv.d(3.5f));
    auto lfoFn = [&](float ph) {
      ph -= std::floor(ph);
      switch (lfoShp) {
        case 1: return ph < 0.25f ? ph * 4.0f : ph < 0.75f ? 2.0f - ph * 4.0f : ph * 4.0f - 4.0f;
        case 2: return ph < 0.5f ? 0.9f : -0.9f;
        case 3: return 2.0f * ph - 1.0f;
        case 4: {
          const int step = static_cast<int>(ph * 4.0f);
          static const float kRnd[4] = {0.65f, -0.35f, 0.85f, -0.75f};
          return kRnd[step & 3];
        }
        default: return std::sin(ph * 6.2831853f);
      }
    };
    constexpr int N = 64;
    ImVec2 pts[N + 1];
    for (int i = 0; i <= N; ++i) {
      const float u = static_cast<float>(i) / static_cast<float>(N);
      pts[i] = ImVec2(lp0.x + pad + u * (lw - pad * 2.0f), midY - lfoFn(u * 2.0f) * amp);
    }
    const ImU32 lcol = lfoTgt != 0 ? C.mod : theme::withAlpha(C.mod, 0.45f);
    dusk::glowPoly(cv.dl, pts, N + 1, lcol, cv.d(1.6f), C.dark);
  }
  dusk::comboField(a, t, cv, SynLfoShape, 592, 472, 148, 22, "Shape");
  dusk::knob(a, t, cv, SynLfoRate, 628, 506, 28, "Rate", 68, C.mod);
  dusk::knob(a, t, cv, SynLfoAmount, 704, 506, 28, "Amount", 68, C.mod);

  dusk::end(cv);
}

// ============================================================================ Keys (K-401 Batch 5 Option A: Dusk Grid)
// 880 x 576 Dusk Grid Visual-First layout preserving all 20 real parameters:
//   Top Voice Bar: 6-model selector (Tine / Reed / Bright Tine / Soft / Grand / Upright) + 24 VOICES + L/R meters
//   Upper Visualiser Trio:
//     1) FM Tine/Bell (or 14-Partial String) Harmonic Spectrum + interactive Muffle LP & 3 kHz Treble Shelf EQ
//     2) Velocity Curve + Bark Depth & Amp/Tine Decay-Release Envelope
//     3) Stereo Tremolo / Auto-Pan L/R scope + normalized tanh Overdrive transfer scope
//   Mid 4 Synthesis Cards:
//     1) Tine, Bark & Tone (Hardness, Muffle, Treble, Vel->Hard, Vel->Muffle, Overdrive + live FM/Hammer readout)
//     2) Envelope & Velocity (Decay, Release, Velocity Sens., Velocity Curve Linear/Soft/Hard)
//     3) Mod & Stereo Stage (Tremolo/Auto-Pan, Trem Rate, Trem Depth, Stereo, Key Pan)
//     4) Tuning & Master (Tune, Detune, Stretch, Volume + Railsback stretch bar)
//   Bottom: 4-Octave Playable Audition Keyboard (C2-C6) with Key-Tracked Pan L->R gradient bar.
constexpr float kKeysW = 880.0f, kKeysH = 576.0f;

// Exact Bessel J_n(x) series for FM tine sideband amplitudes (KeysGen).
double keysBesselJ(int n, double x) {
  double sum = 0.0;
  for (int k = 0; k < 14; ++k) {
    double f1 = 1.0, f2 = 1.0;
    for (int j = 2; j <= k; ++j) f1 *= static_cast<double>(j);
    for (int j = 2; j <= k + n; ++j) f2 *= static_cast<double>(j);
    const double sgn = (k & 1) ? -1.0 : 1.0;
    sum += (sgn / (f1 * f2)) * std::pow(x * 0.5, 2 * k + n);
  }
  return std::fabs(sum);
}

// Exact biquad magnitude (dB) of KeysGen master 2-pole Muffle LP + 3 kHz Treble High-Shelf (Q = 0.707).
double keysToneDb(double hz, double muffleHz, double trebleDb, double sr) {
  constexpr double kTwoPi = 6.283185307179586;
  const double safeSr = std::max(22050.0, sr);
  const double mHz = std::clamp(muffleHz, 500.0, 20000.0);
  // 2-pole Butterworth LP (exact bilinear match near passband/cutoff)
  const double rLp = hz / mHz;
  const double lpMag = 1.0 / std::sqrt(1.0 + rLp * rLp * rLp * rLp);
  // 3 kHz High-Shelf biquad
  const double A = std::pow(10.0, trebleDb / 40.0);
  const double w0 = kTwoPi * 3000.0 / safeSr;
  const double cs = std::cos(w0), sn = std::sin(w0);
  const double al = sn / (2.0 * 0.70710678);
  const double sA = std::sqrt(A);
  const double b0 = A * ((A + 1.0) + (A - 1.0) * cs + 2.0 * sA * al);
  const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cs);
  const double b2 = A * ((A + 1.0) + (A - 1.0) * cs - 2.0 * sA * al);
  const double a0 = (A + 1.0) - (A - 1.0) * cs + 2.0 * sA * al;
  const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cs);
  const double a2 = (A + 1.0) - (A - 1.0) * cs - 2.0 * sA * al;
  const double w = kTwoPi * hz / safeSr;
  const double c1 = std::cos(w), s1 = std::sin(w), c2 = std::cos(2.0 * w), s2 = std::sin(2.0 * w);
  const double nr = (b0 + b1 * c1 + b2 * c2) / a0, ni = -(b1 * s1 + b2 * s2) / a0;
  const double dr = 1.0 + (a1 * c1 + a2 * c2) / a0, di = -(a1 * s1 + a2 * s2) / a0;
  const double shMag = std::hypot(nr, ni) / std::max(1e-9, std::hypot(dr, di));
  return 20.0 * std::log10(std::max(1e-5, lpMag * shMag));
}

// Theme-compliant subtle horizontal divider rule inside Dusk Grid cards.
void keysRule(const dusk::Canvas& cv, float x, float y, float w) {
  cv.dl->AddLine(cv.p(x, y), cv.p(x + w, y), cv.c.gridLine, 1.0f);
}

// Theme-compliant segmented switch with customizable active accent role (e.g. C.mod for Tremolo/Auto-Pan).
bool keysSegCol(App& a, const PluginTarget& t, const dusk::Canvas& cv, int param, float x, float y, float w, float h,
                const char* const* labels, int count, ImU32 activeCol, float fontPt = 9.8f) {
  const Song& s = a.doc.song();
  const ParamId pid = t.pid(param);
  auto desc = describeParam(s, pid);
  if (!desc || desc->choices.empty()) return false;
  const int n = count > 0 ? std::min(count, static_cast<int>(desc->choices.size())) : static_cast<int>(desc->choices.size());
  const int cur = std::clamp(static_cast<int>(std::lround(getParam(s, pid).value_or(0.0))), 0, n - 1);
  bool changed = false;
  const auto& P = theme::pal();
  const ImU32 onTop = theme::mix(P.surface800, activeCol, P.dark ? 0.22f : 0.16f);
  const ImU32 onBot = theme::mix(P.surface900, activeCol, P.dark ? 0.15f : 0.10f);
  const ImU32 onBorder = theme::withAlpha(activeCol, P.dark ? 0.68f : 0.80f);
  ImGui::PushID(param);
  const float cw = w / static_cast<float>(n);
  const float r = cv.d(3.0f);
  for (int i = 0; i < n; ++i) {
    const float sx = x + cw * static_cast<float>(i);
    const ImVec2 p0 = cv.p(sx, y), p1 = cv.p(sx + cw - (i + 1 < n ? 1.5f : 0.0f), y + h);
    ImGui::PushID(i);
    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##kseg", ImVec2(p1.x - p0.x, p1.y - p0.y)) && i != cur) {
      a.doc.setParam(pid, static_cast<double>(i), false);
      changed = true;
    }
    const bool hov = ImGui::IsItemHovered(), on = (i == cur);
    if (i == 0) pui::devItemHere(pid);
    pui::paramMenuItem(a, pid);  // automation, MIDI link and macro menu
    if (on) {
      dusk::vgradRect(cv.dl, p0, p1, onTop, onBot, r);
      cv.dl->AddRect(p0, p1, onBorder, r, 0, 1.0f);
      cv.dl->AddRectFilled(ImVec2(p0.x + cv.d(4.0f), p1.y - cv.d(3.0f)), ImVec2(p1.x - cv.d(4.0f), p1.y - cv.d(1.0f)), activeCol, 1.0f);
    } else {
      dusk::vgradRect(cv.dl, p0, p1, hov ? theme::mix(cv.c.raisedTop, cv.c.text, 0.08f) : cv.c.raisedTop, cv.c.raisedBot, r);
      cv.dl->AddLine(ImVec2(p0.x + r, p0.y + 1.0f), ImVec2(p1.x - r, p0.y + 1.0f), cv.c.cardSheen, 1.0f);
      cv.dl->AddRect(p0, p1, cv.c.raisedBorder, r, 0, 1.0f);
    }
    const char* lbl = labels ? labels[i] : desc->choices[static_cast<size_t>(i)].c_str();
    ImGui::PushFont(on ? app().fontBold : nullptr, cv.font(std::max(9.0f, fontPt)));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(std::max(9.0f, fontPt)), p0, ImVec2(p1.x, p1.y - (on ? cv.d(1.5f) : 0.0f)),
                      on ? activeCol : hov ? cv.c.text : cv.c.textDim, lbl);
    ImGui::PopFont();
    if (hov) a.setHint(desc->name + ": " + desc->choices[static_cast<size_t>(i)]);
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

void editorKeys(App& a, const PluginTarget& t, float width) {
  const PluginState st = *t.state(a.doc.song());
  const dusk::Canvas cv = b2ed::begin(t, width, kKeysW, kKeysH, 40);
  const auto& C = cv.c;
  const auto& P = theme::pal();
  const double sr = a.engine.sampleRate();
  const ImU32 purple = theme::litRole(theme::role::kLfo[0]);
  const ImU32 rose = theme::litRole(theme::role::kLfo[7]);

  // Read live parameter snapshot for DSP-faithful visualisers
  const int model = std::clamp(ed::ival(st, KyModel), 0, 5);
  const double decay = std::clamp(static_cast<double>(ed::val(st, KyDecay, 3.5f)), 0.3, 12.0);
  const double release = std::clamp(static_cast<double>(ed::val(st, KyRelease, 0.25f)), 0.02, 3.0);
  const double hardness = std::clamp(static_cast<double>(ed::val(st, KyHardness, 0.45f)), 0.0, 1.0);
  const double trebleDb = std::clamp(static_cast<double>(ed::val(st, KyTreble, 0.0f)), -12.0, 12.0);
  const double muffleHz = std::clamp(static_cast<double>(ed::val(st, KyMuffle, 9000.0f)), 500.0, 20000.0);
  const double tremRate = std::clamp(static_cast<double>(ed::val(st, KyTremRate, 4.5f)), 0.1, 10.0);
  const double tremDepth = std::clamp(static_cast<double>(ed::val(st, KyTremDepth, 0.15f)), 0.0, 1.0);
  const double stereo = std::clamp(static_cast<double>(ed::val(st, KyStereo, 0.5f)), 0.0, 1.0);
  const double drive = std::clamp(static_cast<double>(ed::val(st, KyDrive, 0.1f)), 0.0, 1.0);
  const double velSens = std::clamp(static_cast<double>(ed::val(st, KyVelocity, 0.7f)), 0.0, 1.0);
  const double velHard = std::clamp(static_cast<double>(ed::val(st, KyVelHardness, 0.0f)), -1.0, 1.0);
  const double stretchCt = std::clamp(static_cast<double>(ed::val(st, KyStretch, 0.0f)), -50.0, 50.0);
  const bool autoPan = ed::ival(st, KyModMode) == 1;
  const int velCurve = std::clamp(ed::ival(st, KyVelCurve), 0, 2);
  const double keyPan = std::clamp(static_cast<double>(ed::val(st, KyKeyPan, 0.0f)), 0.0, 1.0);

  // ---- Top 6-Model Voice Bar (y=8, h=32)
  // B2: under the plugin header its items are on the header row (b2ed strip pass) and the bar is left out.
  if (b2ed::frame(t)) {
    dusk::card(cv, 12, 8, 856, 32);
    dusk::caption(cv, 22, 19, 168, "MODEL");
  }
  static const char* kModels[6] = {"Tine", "Reed", "Bright Tine", "Soft", "Grand", "Upright"};
  if (b2ed::items(t)) {
  keysSegCol(a, t, cv, KyModel, 204, 13, 474, 22, kModels, 6, C.hot, 9.6f);
  // Subtle model info badge with translated tooltip
  {
    const ImVec2 ip0 = cv.p(686, 14), ip1 = cv.p(704, 34);
    cv.dl->AddRectFilled(ip0, ip1, C.fieldBg, cv.d(3.0f));
    cv.dl->AddRect(ip0, ip1, C.fieldBorder, cv.d(3.0f), 0, 1.0f);
    ImGui::PushFont(app().fontMonoBold, cv.font(9.5f));
    theme::centreText(cv.dl, ImGui::GetFont(), cv.font(9.5f), ip0, ip1, C.textDim, "i");
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ip0);
    ImGui::InvisibleButton("##kinfo", ImVec2(ip1.x - ip0.x, ip1.y - ip0.y));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", i18n::tr("Tine / Reed / Bright tine / Soft: modelled electric pianos\nGrand / Upright piano: hammered-string models"));
  }
  const dusk::Canvas& cvBar = cv;
  const dusk::Canvas cv = b2ed::pulled(cvBar, 64);  // (the voice count and meter next to the switch on the header row)
  dusk::caption(cv, 712, 19, 120, "", "24 VOICES", C.textDim);
  const float outDb = dusk::tapPeakDb(t.tap(a));
  dusk::meterBar(cv, 841, 14, 10, 20, outDb, false, 48.0f);  // one bar: the tap is mono
  }
  if (b2ed::inStrip()) return;

  // ---- Upper Visualiser Trio (y=48, h=156)
  // 1. Harmonic Spectrum & Tone EQ (x=12, w=288)
  dusk::card(cv, 12, 48, 288, 156);
  {
    static const char* kMdlTag[6] = {"TINE \xC2\xB7 14f", "REED \xC2\xB7 7f", "BRIGHT TINE \xC2\xB7 19f", "SOFT \xC2\xB7 14f",
                                     "GRAND \xC2\xB7 14-PARTIAL", "UPRIGHT \xC2\xB7 14-PARTIAL"};
    dusk::caption(cv, 22, 56, 268, "HARMONIC SPECTRUM & EQ", kMdlTag[model], C.hot);
    const auto wRect = dusk::well(cv, 22, 72, 268, 122);
    const ImVec2 wp0 = wRect.first, wp1 = wRect.second;
    const float ww = wp1.x - wp0.x, wh = wp1.y - wp0.y;
    const float padL = cv.d(24.0f), padR = cv.d(8.0f), padT = cv.d(15.0f), padB = cv.d(15.0f);
    const float pw = std::max(10.0f, ww - padL - padR), ph = std::max(10.0f, wh - padT - padB);
    const double fMin = 120.0, fMax = 18000.0;
    const double logSpan = std::log10(fMax / fMin);
    auto fToX = [&](double f) {
      return wp0.x + padL + static_cast<float>(std::clamp(std::log10(std::clamp(f, fMin, fMax) / fMin) / logSpan, 0.0, 1.0)) * pw;
    };
    const float y0 = wp0.y + padT + ph * 0.42f;
    auto dbToY = [&](double db) {
      return std::clamp(y0 - static_cast<float>(db) * (ph * 0.56f / 20.0f), wp0.y + padT + cv.d(2.0f), wp0.y + padT + ph - cv.d(1.0f));
    };

    // Frequency gridlines
    const double gridF[4] = {250.0, 1000.0, 3000.0, 15000.0};
    const char* gridL[4] = {"250", "1k", "3k", "15k"};
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    for (int i = 0; i < 4; ++i) {
      const float gx = fToX(gridF[i]);
      dusk::dashedLine(cv.dl, ImVec2(gx, wp0.y + padT), ImVec2(gx, wp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
      const ImVec2 ts = ui::TextSizeExact(gridL[i]);
      cv.dl->AddText(ImVec2(gx - ts.x * 0.5f, wp1.y - cv.d(11.5f)), C.textFaint, gridL[i]);
    }
    // Muffle frequency vertical marker
    {
      const float mx = fToX(muffleHz);
      dusk::dashedLine(cv.dl, ImVec2(mx, wp0.y + padT), ImVec2(mx, wp0.y + padT + ph), theme::withAlpha(C.mod, 0.36f), cv.d(2.0f), cv.d(3.0f));
    }
    // dB gridlines (+12, 0, -12, -24)
    const int dbs[4] = {12, 0, -12, -24};
    for (int db : dbs) {
      const float gy = dbToY(static_cast<double>(db));
      dusk::dashedLine(cv.dl, ImVec2(wp0.x + padL, gy), ImVec2(wp0.x + padL + pw, gy), db == 0 ? C.gridLine : C.gridSub, cv.d(2.0f), cv.d(3.0f));
      char dbBuf[8];
      std::snprintf(dbBuf, sizeof dbBuf, db > 0 ? "+%d" : "%d", db);
      const ImVec2 ts = ui::TextSizeExact(dbBuf);
      cv.dl->AddText(ImVec2(wp0.x + padL - cv.d(3.5f) - ts.x, gy - ts.y * 0.5f), C.textFaint, dbBuf);
    }
    ImGui::PopFont();

    // Exact partials for C4 (261.63 Hz) at vel = 0.85 mapped through velocity curve
    const double f0 = 261.63;
    const double vRaw = 0.85;
    const double vEff = velCurve == 1 ? std::sqrt(vRaw) : velCurve == 2 ? vRaw * vRaw : vRaw;
    if (model < 4) {
      static const double modRatio[4] = {1.0, 2.0, 1.0, 1.0};
      static const double bellRatio[4] = {14.0, 7.0, 19.0, 14.0};
      static const double bellAmt[4] = {0.25, 0.10, 0.45, 0.05};
      static const double hardScale[4] = {1.0, 0.8, 1.35, 0.55};
      const double hard = std::clamp(hardness * hardScale[model] + velHard * (vEff - 0.5), 0.0, 2.0);
      const double idx = hard * (0.4 + 1.6 * vEff);
      for (int k = 0; k < 9; ++k) {
        const double fn = f0 * (1.0 + static_cast<double>(k) * modRatio[model]);
        if (fn > fMax) break;
        const double amp = keysBesselJ(k, idx) * std::pow(10.0, keysToneDb(fn, muffleHz, trebleDb, sr) / 20.0);
        const double db = 20.0 * std::log10(std::max(1e-5, amp * 1.45));
        if (db < -26.0) continue;
        const float bx = fToX(fn), by = dbToY(std::max(-24.0, db));
        cv.dl->AddLine(ImVec2(bx, wp0.y + padT + ph), ImVec2(bx, by), theme::withAlpha(C.hot, 0.88f), cv.d(3.0f));
        cv.dl->AddCircleFilled(ImVec2(bx, by), cv.d(1.9f), C.textHi, 10);
      }
      // Bell partial spike
      const double fBell = f0 * bellRatio[model];
      const double bellAmp = std::clamp(idx * bellAmt[model], 0.04, 1.2) * std::pow(10.0, keysToneDb(fBell, muffleHz, trebleDb, sr) / 20.0);
      const double bellDb = std::clamp(20.0 * std::log10(std::max(1e-5, bellAmp * 1.1)), -22.0, 8.0);
      const float bx = fToX(fBell), by = dbToY(bellDb);
      cv.dl->AddLine(ImVec2(bx, wp0.y + padT + ph), ImVec2(bx, by), theme::withAlpha(purple, 0.92f), cv.d(3.4f));
      dusk::glowDot(cv.dl, ImVec2(bx, by), cv.d(2.6f), purple, C.dark);
      char bLbl[16];
      std::snprintf(bLbl, sizeof bLbl, "%.0ff BELL", bellRatio[model]);
      ImGui::PushFont(a.fontMono, cv.font(9.0f));
      const ImVec2 bts = ui::TextSizeExact(bLbl);
      cv.dl->AddText(ImVec2(bx - cv.d(6.0f) - bts.x, by - bts.y * 0.5f), purple, bLbl);
      ImGui::PopFont();
    } else {
      // Hammered-string 14-partial model (Grand / Upright exact startPiano formula)
      const bool upright = model == 5;
      const double hard = std::clamp(hardness + velHard * (vEff - 0.5) + (upright ? 0.15 : 0.0), 0.0, 1.0);
      const double B = upright ? 0.0004 : 0.00025;
      const double tilt = 2.2 - 1.6 * hard * (0.5 + 0.5 * vEff);
      const double strike = upright ? 0.14 : 0.12;
      for (int n = 1; n <= 14; ++n) {
        const double fn = static_cast<double>(n) * f0 * std::sqrt(1.0 + B * n * n);
        if (fn > fMax) break;
        const double a0 = std::pow(static_cast<double>(n), -tilt) * std::fabs(std::sin(3.14159265358979 * n * strike)) + 1e-4;
        const double amp = a0 * std::pow(10.0, keysToneDb(fn, muffleHz, trebleDb, sr) / 20.0);
        const double db = 20.0 * std::log10(std::max(1e-5, amp * 2.2));
        if (db < -26.0) continue;
        const float bx = fToX(fn), by = dbToY(std::max(-24.0, db));
        const ImU32 pcol = n <= 4 ? C.hot : purple;
        cv.dl->AddLine(ImVec2(bx, wp0.y + padT + ph), ImVec2(bx, by), theme::withAlpha(pcol, 0.88f), cv.d(2.8f));
        cv.dl->AddCircleFilled(ImVec2(bx, by), cv.d(1.7f), C.textHi, 10);
      }
    }

    // Master Muffle LP + 3 kHz Treble High-Shelf EQ response curve
    constexpr int kEqN = 96;
    ImVec2 eqPts[kEqN + 1];
    for (int i = 0; i <= kEqN; ++i) {
      const double f = fMin * std::pow(fMax / fMin, static_cast<double>(i) / static_cast<double>(kEqN));
      eqPts[i] = ImVec2(fToX(f), dbToY(keysToneDb(f, muffleHz, trebleDb, sr)));
    }
    dusk::fillUnder(cv.dl, eqPts, kEqN + 1, wp0.y + padT + ph, C.mod, 0.16f, 0.0f, wp0.y + padT);
    dusk::glowPoly(cv.dl, eqPts, kEqN + 1, C.mod, cv.d(1.65f), C.dark);
    const ImVec2 mNode(fToX(muffleHz), dbToY(keysToneDb(muffleHz, muffleHz, trebleDb, sr)));
    dusk::glowDot(cv.dl, mNode, cv.d(3.2f), C.mod, C.dark);
    cv.dl->AddCircleFilled(mNode, cv.d(1.8f), C.wellBg, 12);

    // Top-inside scope labels
    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(wp0.x + padL + cv.d(2.0f), wp0.y + cv.d(3.5f)), C.hot, model < 4 ? "FM TINE + BELL" : "14-PARTIAL STRING");
    const char* eqLbl = "MUFFLE + TREBLE EQ";
    const ImVec2 ets = ui::TextSizeExact(eqLbl);
    cv.dl->AddText(ImVec2(wp1.x - padR - ets.x, wp0.y + cv.d(3.5f)), C.mod, eqLbl);
    ImGui::PopFont();

    // Interactive EQ drag: horizontal = Muffle LP cutoff, vertical = Treble shelf gain
    dusk::graphDrag(a, t, "##keys_eq", wp0, wp1, KyMuffle, KyTreble, "Tone: drag sideways for the muffle cutoff, up or down for treble");
  }

  // 2. Velocity Bark & Decay/Release Envelope (x=310, w=282)
  dusk::card(cv, 310, 48, 282, 156);
  {
    char vsBuf[24];
    std::snprintf(vsBuf, sizeof vsBuf, "VEL SENS %.0f%%", velSens * 100.0);
    dusk::caption(cv, 320, 56, 262, "VELOCITY BARK & ENVELOPE", vsBuf, C.led);
    auto [vp0, vp1] = dusk::well(cv, 320, 72, 262, 122);
    const float ww = vp1.x - vp0.x, wh = vp1.y - vp0.y;
    const float padL = cv.d(9.0f), padR = cv.d(9.0f), padT = cv.d(15.0f), padB = cv.d(15.0f);
    const float ph = std::max(10.0f, wh - padT - padB);
    const float splitX = vp0.x + padL + (ww - padL - padR) * 0.44f;

    // Left 44%: Velocity Curve + Bark depth
    const float vw = std::max(10.0f, splitX - (vp0.x + padL) - cv.d(8.0f));
    cv.dl->AddLine(ImVec2(splitX - cv.d(2.0f), vp0.y + padT), ImVec2(splitX - cv.d(2.0f), vp0.y + padT + ph), C.gridLine, 1.0f);
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, vp0.y + padT + ph * 0.5f), ImVec2(vp0.x + padL + vw, vp0.y + padT + ph * 0.5f), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(vp0.x + padL, vp0.y + padT + ph), ImVec2(vp0.x + padL + vw, vp0.y + padT), C.gridLine, cv.d(2.0f), cv.d(3.0f));
    constexpr int kVN = 40;
    ImVec2 vPts[kVN + 1], bPts[kVN + 1];
    for (int i = 0; i <= kVN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kVN);
      const double vc = velCurve == 1 ? std::sqrt(u) : velCurve == 2 ? u * u : u;
      const double ampG = std::clamp(1.0 - velSens + velSens * vc, 0.0, 1.0);
      const double bark = std::clamp(hardness * 0.72 + velHard * (vc - 0.5) * 0.65 + 0.10 * vc, 0.0, 1.0);
      vPts[i] = ImVec2(vp0.x + padL + static_cast<float>(u) * vw, vp0.y + padT + ph - static_cast<float>(ampG) * ph);
      bPts[i] = ImVec2(vp0.x + padL + static_cast<float>(u) * vw, vp0.y + padT + ph - static_cast<float>(bark) * ph);
    }
    dusk::fillUnder(cv.dl, vPts, kVN + 1, vp0.y + padT + ph, C.hot, 0.22f, 0.0f, vp0.y + padT);
    dusk::glowPoly(cv.dl, vPts, kVN + 1, C.hot, cv.d(1.6f), C.dark);
    cv.dl->AddPolyline(bPts, kVN + 1, purple, 0, cv.d(1.3f));
    const double vc85 = velCurve == 1 ? std::sqrt(0.85) : velCurve == 2 ? 0.85 * 0.85 : 0.85;
    const double g85 = std::clamp(1.0 - velSens + velSens * vc85, 0.0, 1.0);
    dusk::glowDot(cv.dl, ImVec2(vp0.x + padL + 0.85f * vw, vp0.y + padT + ph - static_cast<float>(g85) * ph), cv.d(2.6f), C.hot, C.dark);

    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(vp0.x + padL, vp0.y + cv.d(3.5f)), C.hot, "VEL CURVE \xC2\xB7 BARK");
    static const char* kCurveLbl[3] = {"LINEAR", "SOFT (\xE2\x88\x9Av)", "HARD (v\xC2\xB2)"};
    cv.dl->AddText(ImVec2(vp0.x + padL, vp1.y - cv.d(11.5f)), C.textDim, kCurveLbl[velCurve]);
    char bkBuf[16];
    std::snprintf(bkBuf, sizeof bkBuf, "%+.0f%%", velHard * 100.0);
    const ImVec2 bkts = ui::TextSizeExact(bkBuf);
    cv.dl->AddText(ImVec2(vp0.x + padL + vw - bkts.x, vp1.y - cv.d(11.5f)), purple, bkBuf);

    // Right 56%: Amp Decay/Release + Tine ModEnv
    const float ex = splitX + cv.d(6.0f);
    const float ew = std::max(10.0f, (vp1.x - padR) - ex);
    dusk::dashedLine(cv.dl, ImVec2(ex, vp0.y + padT + ph * 0.5f), ImVec2(ex + ew, vp0.y + padT + ph * 0.5f), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const float relStart = 0.70f;
    constexpr int kEN = 64;
    ImVec2 aPts[kEN + 1], mPts[kEN + 1];
    for (int i = 0; i <= kEN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kEN);
      double av = 0.0, mv = 0.0;
      if (u <= relStart) {
        const double tSec = (u / relStart) * 2.8;
        av = std::exp(-tSec / (decay * 0.42));
        mv = std::exp(-tSec / 0.25);
      } else {
        const double a0 = std::exp(-2.8 / (decay * 0.42));
        const double tr = ((u - relStart) / (1.0 - relStart)) * 0.8;
        av = a0 * std::exp(-tr / (release * 0.55));
        mv = 0.0;
      }
      aPts[i] = ImVec2(ex + static_cast<float>(u) * ew, vp0.y + padT + ph - static_cast<float>(av) * ph * 0.94f);
      mPts[i] = ImVec2(ex + static_cast<float>(u) * ew, vp0.y + padT + ph - static_cast<float>(mv) * ph * 0.94f);
    }
    const float rx = ex + relStart * ew;
    dusk::dashedLine(cv.dl, ImVec2(rx, vp0.y + padT), ImVec2(rx, vp0.y + padT + ph), theme::withAlpha(C.hot, 0.36f), cv.d(2.0f), cv.d(3.0f));
    dusk::fillUnder(cv.dl, aPts, kEN + 1, vp0.y + padT + ph, C.led, 0.22f, 0.0f, vp0.y + padT);
    dusk::glowPoly(cv.dl, aPts, kEN + 1, C.led, cv.d(1.65f), C.dark);
    cv.dl->AddPolyline(mPts, kEN + 1, C.mod, 0, cv.d(1.3f));

    cv.dl->AddText(ImVec2(ex, vp0.y + cv.d(3.5f)), C.led, "AMP & TINE");
    char drBuf[28];
    if (release < 1.0) std::snprintf(drBuf, sizeof drBuf, "%.1f s / %.0f ms", decay, release * 1000.0);
    else std::snprintf(drBuf, sizeof drBuf, "%.1f s / %.1f s", decay, release);
    const ImVec2 drts = ui::TextSizeExact(drBuf);
    cv.dl->AddText(ImVec2(ex + ew - drts.x, vp0.y + cv.d(3.5f)), C.textDim, drBuf);
    cv.dl->AddText(ImVec2(ex, vp1.y - cv.d(11.5f)), C.mod, "TINE ATK");
    cv.dl->AddText(ImVec2(rx + cv.d(3.0f), vp1.y - cv.d(11.5f)), C.textFaint, "OFF");
    ImGui::PopFont();
  }

  // 3. Stereo Tremolo / Auto-Pan & Tanh Overdrive (x=602, w=266)
  dusk::card(cv, 602, 48, 266, 156);
  {
    dusk::caption(cv, 612, 56, 246, "TREMOLO / PAN & OVERDRIVE", autoPan ? "AUTO-PAN MODE" : "TREMOLO MODE", C.mod);
    auto [tp0, tp1] = dusk::well(cv, 612, 72, 246, 122);
    const float ww = tp1.x - tp0.x, wh = tp1.y - tp0.y;
    const float padL = cv.d(9.0f), padR = cv.d(9.0f), padT = cv.d(15.0f), padB = cv.d(15.0f);
    const float ph = std::max(10.0f, wh - padT - padB);
    const float splitX = tp0.x + padL + (ww - padL - padR) * 0.64f;

    // Left 64%: Exact L/R Stereo Tremolo / Auto-Pan curves from KeysGen::render
    const float tw = std::max(10.0f, splitX - (tp0.x + padL) - cv.d(7.0f));
    dusk::dashedLine(cv.dl, ImVec2(tp0.x + padL, tp0.y + padT + ph * 0.5f), ImVec2(tp0.x + padL + tw, tp0.y + padT + ph * 0.5f), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    const double animPh = 0.0;  // the engine's LFO phase is not published: drawn at a fixed phase, not a clock-driven animation
    constexpr int kTN = 64;
    ImVec2 ptsL[kTN + 1], ptsR[kTN + 1];
    for (int i = 0; i <= kTN; ++i) {
      const double u = static_cast<double>(i) / static_cast<double>(kTN);
      const double s = std::sin(6.28318530718 * (2.0 * u + animPh));
      double gl = 1.0, gr = 1.0;
      if (autoPan) {
        const double p = std::clamp(s * tremDepth, -1.0, 1.0);
        const double ang = (p + 1.0) * 0.78539816339;
        gl = std::cos(ang);
        gr = std::sin(ang);
      } else {
        gl = 1.0 - tremDepth * (0.5 + 0.5 * s * stereo + 0.5 * (1.0 - stereo));
        gr = 1.0 - tremDepth * (0.5 - 0.5 * s * stereo + 0.5 * (1.0 - stereo));
      }
      ptsL[i] = ImVec2(tp0.x + padL + static_cast<float>(u) * tw, tp0.y + padT + ph * static_cast<float>(1.0 - gl * 0.92));
      ptsR[i] = ImVec2(tp0.x + padL + static_cast<float>(u) * tw, tp0.y + padT + ph * static_cast<float>(1.0 - gr * 0.92));
    }
    dusk::fillUnder(cv.dl, ptsL, kTN + 1, tp0.y + padT + ph, C.hot, 0.20f, 0.0f, tp0.y + padT);
    dusk::glowPoly(cv.dl, ptsL, kTN + 1, C.hot, cv.d(1.6f), C.dark);
    cv.dl->AddPolyline(ptsR, kTN + 1, C.mod, 0, cv.d(1.45f));

    ImGui::PushFont(a.fontMono, cv.font(9.0f));
    cv.dl->AddText(ImVec2(tp0.x + padL, tp0.y + cv.d(3.5f)), C.hot, autoPan ? "AUTO-PAN L/R" : "TREMOLO L/R");
    char trBuf[24];
    std::snprintf(trBuf, sizeof trBuf, "%.1f Hz \xC2\xB7 %.0f%%", tremRate, tremDepth * 100.0);
    const ImVec2 trts = ui::TextSizeExact(trBuf);
    cv.dl->AddText(ImVec2(tp0.x + padL + tw - trts.x, tp0.y + cv.d(3.5f)), C.mod, trBuf);
    {
      const float lx = dusk::legendItem(cv, ImVec2(tp0.x + padL, tp1.y - cv.d(11.5f)), C.hot, false, "L", C.textFaint);
      dusk::legendItem(cv, ImVec2(lx, tp1.y - cv.d(11.5f)), C.mod, false, "R", C.textFaint);
    }
    char spBuf[20];
    std::snprintf(spBuf, sizeof spBuf, "ST %.0f%%", stereo * 100.0);
    const ImVec2 spts = ui::TextSizeExact(spBuf);
    cv.dl->AddText(ImVec2(tp0.x + padL + tw - spts.x, tp1.y - cv.d(11.5f)), C.textDim, spBuf);

    // Right 36%: Exact normalized tanh Overdrive transfer curve
    cv.dl->AddLine(ImVec2(splitX, tp0.y + padT), ImVec2(splitX, tp0.y + padT + ph), C.gridLine, 1.0f);
    const float ox = splitX + cv.d(7.0f);
    const float ow = std::max(10.0f, (tp1.x - padR) - ox);
    dusk::dashedLine(cv.dl, ImVec2(ox, tp0.y + padT + ph * 0.5f), ImVec2(ox + ow, tp0.y + padT + ph * 0.5f), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(ox + ow * 0.5f, tp0.y + padT), ImVec2(ox + ow * 0.5f, tp0.y + padT + ph), C.gridSub, cv.d(2.0f), cv.d(3.0f));
    dusk::dashedLine(cv.dl, ImVec2(ox, tp0.y + padT + ph), ImVec2(ox + ow, tp0.y + padT), C.gridLine, cv.d(2.0f), cv.d(3.0f));
    const double dFac = 1.0 + drive * 5.0;
    const double dNorm = std::tanh(dFac * 0.5);
    constexpr int kDN = 36;
    ImVec2 dPts[kDN + 1];
    for (int i = 0; i <= kDN; ++i) {
      const double u = -1.0 + 2.0 * static_cast<double>(i) / static_cast<double>(kDN);
      const double v = std::tanh(u * 0.5 * dFac) / dNorm;
      dPts[i] = ImVec2(ox + static_cast<float>(u + 1.0) * 0.5f * ow, tp0.y + padT + static_cast<float>(1.0 - v) * 0.5f * ph);
    }
    dusk::glowPoly(cv.dl, dPts, kDN + 1, rose, cv.d(1.65f), C.dark);
    cv.dl->AddText(ImVec2(ox, tp0.y + cv.d(3.5f)), rose, "OVERDRIVE");
    char odBuf[20];
    std::snprintf(odBuf, sizeof odBuf, "%.0f%% TANH", drive * 100.0);
    const ImVec2 odts = ui::TextSizeExact(odBuf);
    cv.dl->AddText(ImVec2(ox + ow - odts.x, tp1.y - cv.d(11.5f)), rose, odBuf);
    ImGui::PopFont();
  }

  // Formatting helpers with clean uniform unit spacing
  auto fmtPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
    return std::string(b);
  };
  auto fmtSignedPct = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.0f%%", v * 100.0);
    return std::string(b);
  };
  auto fmtHz = [](double v) {
    char b[20];
    if (v >= 1000.0) std::snprintf(b, sizeof b, "%.1f kHz", v / 1000.0);
    else std::snprintf(b, sizeof b, "%.0f Hz", v);
    return std::string(b);
  };
  auto fmtDb = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.1f dB", v);
    return std::string(b);
  };
  auto fmtSec = [](double v) {
    char b[16];
    if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
    else std::snprintf(b, sizeof b, "%.1f s", v);
    return std::string(b);
  };
  auto fmtRate = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f Hz", v);
    return std::string(b);
  };
  auto fmtSignedCt = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%+.0f ct", v);
    return std::string(b);
  };
  auto fmtDetune = [](double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.1f ct", v);
    return std::string(b);
  };

  // ---- Mid Four Dusk Grid Synthesis Cards (y=214, h=244)
  // Card 1: Tine, Bark & Tone (6 params: Hardness, Muffle, Treble, Vel->Hard, Vel->Muffle, Overdrive)
  dusk::card(cv, 12, 214, 294, 244, true);
  dusk::caption(cv, 22, 223, 274, "TINE, BARK & TONE", model < 4 ? "FM + BIQUAD" : "STRING + BIQUAD", C.hot);
  dusk::knob(a, t, cv, KyHardness, 62, 244, 38, "Hardness", 84, C.hot, true, fmtPct);
  dusk::knob(a, t, cv, KyMuffle, 159, 244, 38, "Muffle", 84, C.mod, false, fmtHz);
  dusk::knob(a, t, cv, KyTreble, 256, 244, 38, "Treble", 84, C.mod, false, fmtDb);
  keysRule(cv, 22, 323, 274);
  dusk::knob(a, t, cv, KyVelHardness, 62, 336, 34, "Vel \xE2\x86\x92 Hard", 84, purple, false, fmtSignedPct);
  dusk::knob(a, t, cv, KyVelMuffle, 159, 336, 34, "Vel \xE2\x86\x92 Muffle", 88, purple, false, fmtPct);
  dusk::knob(a, t, cv, KyDrive, 256, 336, 34, "Overdrive", 84, rose, false, fmtPct);
  {
    const double v85 = velCurve == 1 ? std::sqrt(0.85) : velCurve == 2 ? 0.85 * 0.85 : 0.85;
    char fmBuf[48];
    if (model < 4) {
      static const double hardScale[4] = {1.0, 0.8, 1.35, 0.55};
      static const double bellRatio[4] = {14.0, 7.0, 19.0, 14.0};
      static const double bellAmt[4] = {0.25, 0.10, 0.45, 0.05};
      const double h = std::clamp(hardness * hardScale[model] + velHard * (v85 - 0.5), 0.0, 2.0);
      const double idx = h * (0.4 + 1.6 * v85);
      std::snprintf(fmBuf, sizeof fmBuf, "%.2f rad \xC2\xB7 %.0ff Bell %.0f%%", idx, bellRatio[model], bellAmt[model] * 100.0);
      dusk::readout(cv, 22, 424, 274, 22, "FM Index (vel 85%)", fmBuf, static_cast<float>(std::clamp(idx / 3.5, 0.0, 1.0)), C.hot, false, C.text);
    } else {
      const double h = std::clamp(hardness + velHard * (v85 - 0.5) + (model == 5 ? 0.15 : 0.0), 0.0, 1.0);
      std::snprintf(fmBuf, sizeof fmBuf, "14 Partials \xC2\xB7 Knock %.0f%%", h * v85 * 100.0);
      dusk::readout(cv, 22, 424, 274, 22, model == 5 ? "Upright Hammer" : "Grand Hammer", fmBuf, static_cast<float>(h), C.hot, false, C.text);
    }
  }

  // Card 2: Envelope & Velocity (4 params: Decay, Release, Velocity Sens., Velocity Curve)
  dusk::card(cv, 316, 214, 176, 244);
  {
    static const char* kCurveCap[3] = {"LINEAR", "SOFT", "HARD"};
    dusk::caption(cv, 326, 223, 156, "ENVELOPE & VELOCITY", kCurveCap[velCurve], C.led);
  }
  dusk::knob(a, t, cv, KyDecay, 362, 244, 36, "Decay", 74, C.led, false, fmtSec);
  dusk::knob(a, t, cv, KyRelease, 446, 244, 36, "Release", 74, C.led, false, fmtSec);
  keysRule(cv, 326, 321, 156);
  dusk::knob(a, t, cv, KyVelocity, 404, 333, 34, "Velocity Sens.", 116, C.hot, false, fmtPct);
  dusk::caption(cv, 326, 408, 156, "VELOCITY CURVE");
  {
    static const char* kVelLbl[3] = {"Linear", "Soft", "Hard"};
    keysSegCol(a, t, cv, KyVelCurve, 326, 423, 156, 23, kVelLbl, 3, C.hot, 9.4f);
  }

  // Card 3: Mod & Stereo Stage (5 params: ModMode, TremRate, TremDepth, Stereo, KeyPan)
  dusk::card(cv, 502, 214, 184, 244);
  {
    char rCap[16];
    std::snprintf(rCap, sizeof rCap, "%.1f Hz", tremRate);
    dusk::caption(cv, 512, 223, 164, "MOD & STEREO STAGE", rCap, C.mod);
  }
  {
    static const char* kModLbl[2] = {"Tremolo", "Auto-Pan"};
    keysSegCol(a, t, cv, KyModMode, 512, 242, 164, 23, kModLbl, 2, C.mod, 9.4f);
  }
  dusk::knob(a, t, cv, KyTremRate, 552, 278, 36, "Trem Rate", 78, C.mod, false, fmtRate);
  dusk::knob(a, t, cv, KyTremDepth, 636, 278, 36, "Trem Depth", 78, C.mod, false, fmtPct);
  keysRule(cv, 512, 353, 164);
  dusk::knob(a, t, cv, KyStereo, 552, 366, 34, "Stereo", 78, C.hot, false, fmtPct);
  dusk::knob(a, t, cv, KyKeyPan, 636, 366, 34, "Key Pan", 78, C.hot, false, fmtPct);

  // Card 4: Tuning & Master (4 params: Tune, Detune, Stretch, Volume)
  dusk::card(cv, 696, 214, 172, 244);
  {
    char sCap[16];
    std::snprintf(sCap, sizeof sCap, "%+.0f ct", stretchCt);
    dusk::caption(cv, 706, 223, 152, "TUNING & MASTER", sCap, C.textDim);
  }
  dusk::knob(a, t, cv, KyTune, 744, 244, 36, "Tune", 72, C.textDim, false, fmtSignedCt);
  dusk::knob(a, t, cv, KyDetune, 820, 244, 36, "Detune", 72, C.textDim, false, fmtDetune);
  dusk::knob(a, t, cv, KyStretch, 744, 332, 36, "Stretch", 72, purple, false, fmtSignedCt);
  dusk::knob(a, t, cv, KyVolume, 820, 332, 36, "Volume", 72, C.led, true, fmtPct);
  {
    char rbBuf[20];
    std::snprintf(rbBuf, sizeof rbBuf, "%+.0f ct/oct", stretchCt);
    dusk::readout(cv, 706, 424, 152, 22, "Railsback", rbBuf, static_cast<float>((stretchCt + 50.0) / 100.0), purple, true, purple);
  }

  // ---- Bottom: Playable 4-Octave Audition Keyboard (C2-C6) with Key-Tracked Pan Gradient (y=468, h=98)
  dusk::card(cv, 12, 468, 856, 98);
  {
    const keylight::ChannelLights* chLit = t.isChannel() ? keylight::lights(a, t.owner) : nullptr;
    // Collect active notes for the right-side readout
    std::string activeNotes;
    int shownNotes = 0;
    if (chLit) {
      for (int n = 36; n <= 84 && shownNotes < 6; ++n) {
        if (chLit->key(n) > 0.02f) {
          if (!activeNotes.empty()) activeNotes += " \xC2\xB7 ";
          activeNotes += ed::noteName(n);
          ++shownNotes;
        }
      }
    }
    char kCap[72];
    std::snprintf(kCap, sizeof kCap, "AUDITION KEYBOARD (C2\xE2\x80\x93" "C6) \xC2\xB7 KEY-TRACKED PAN L\xE2\x86\x92R %.0f%%", keyPan * 100.0);
    const std::string rightCap = activeNotes.empty() ? std::string("CLICK OR DRAG TO AUDITION") : ("PLAYING: " + activeNotes);
    dusk::caption(cv, 22, 476, 836, kCap, rightCap.c_str(), activeNotes.empty() ? C.textFaint : C.hot);

    // Key-Tracked Pan L->R gradient strip above the keys
    const ImVec2 gp0 = cv.p(22, 492), gp1 = cv.p(858, 496);
    const float gAlpha = static_cast<float>(0.32 + 0.68 * keyPan);
    const ImU32 gLeft = theme::withAlpha(C.mod, gAlpha);
    const ImU32 gMid = theme::withAlpha(C.textDim, gAlpha * 0.45f);
    const ImU32 gRight = theme::withAlpha(C.hot, gAlpha);
    const float gMidX = (gp0.x + gp1.x) * 0.5f;
    cv.dl->AddRectFilledMultiColor(gp0, ImVec2(gMidX, gp1.y), gLeft, gMid, gMid, gLeft);
    cv.dl->AddRectFilledMultiColor(ImVec2(gMidX, gp0.y), gp1, gMid, gRight, gRight, gMid);

    // 4-octave keyboard: C2 (MIDI 36) to C6 (MIDI 84), 29 white keys
    static const int wOff[7] = {0, 2, 4, 5, 7, 9, 11};
    static const int bAfter[7] = {1, 1, 0, 1, 1, 1, 0};
    constexpr int kLowNote = 36;
    constexpr int kWhites = 29;
    const ImVec2 kp0 = cv.p(22, 497), kp1 = cv.p(858, 557);
    const float kw = kp1.x - kp0.x, kh = kp1.y - kp0.y;
    const float ww = kw / static_cast<float>(kWhites), bh = kh * 0.60f, bw = ww * 0.62f;
    auto whiteNote = [](int i) { return kLowNote + (i / 7) * 12 + wOff[i % 7]; };

    ImGui::SetCursorScreenPos(kp0);
    ImGui::PushID("keys_kbd");
    ImGui::InvisibleButton("##keys_kbd", ImVec2(kw, kh));
    const bool hov = ImGui::IsItemHovered();
    const bool act = ImGui::IsItemActive();
    const ImVec2 mp = ImGui::GetIO().MousePos;
    int hoverNote = -1;
    float clickVel = 0.85f;
    if (hov) {
      clickVel = std::clamp(0.35f + 0.65f * ((mp.y - kp0.y) / std::max(1.0f, kh)), 0.25f, 1.0f);
      for (int i = 0; i < kWhites && hoverNote < 0; ++i) {
        if (bAfter[i % 7] && i + 1 < kWhites) {
          const float bx = kp0.x + static_cast<float>(i + 1) * ww - bw * 0.5f;
          if (mp.x >= bx && mp.x < bx + bw && mp.y < kp0.y + bh) hoverNote = whiteNote(i) + 1;
        }
      }
      if (hoverNote < 0) hoverNote = whiteNote(std::clamp(static_cast<int>((mp.x - kp0.x) / ww), 0, kWhites - 1));
    }
    static keyglide::Held keysHeld;
    const int playing = keyglide::followItem(a, t.isChannel() ? t.owner : kNoId, hoverNote, keysHeld, clickVel);
    keyglide::devNote("keys", kp0, kp1, kLowNote, kWhites, playing);

    // Theme-compliant sleek Dusk Grid piano key colors (zero light-neutral literals!)
    const ImU32 kBed = C.wellBg;
    const ImU32 kWhiteTop = C.dark ? theme::mix(P.surface800, P.surface700, 0.55f) : theme::mix(P.surface800, P.paper, 0.78f);
    const ImU32 kWhiteBot = C.dark ? theme::mix(P.surface900, P.surface800, 0.62f) : theme::mix(P.surface800, P.paper, 0.52f);
    const ImU32 kBlackTop = C.dark ? P.surface950 : theme::mix(P.surface600, P.ink, 0.70f);
    const ImU32 kBlackBot = C.dark ? P.field : theme::mix(P.surface600, P.ink, 0.85f);
    cv.dl->AddRectFilled(kp0, kp1, kBed, cv.d(3.0f));

    for (int i = 0; i < kWhites; ++i) {
      const int note = whiteNote(i);
      const float x0 = kp0.x + static_cast<float>(i) * ww;
      const ImVec2 a0(x0 + 0.8f, kp0.y + 0.5f), a1(x0 + ww - 0.8f, kp1.y - 0.5f);
      const float litAmt = (act && note == playing) ? 1.0f : chLit ? chLit->key(note) : 0.0f;
      const bool isLit = litAmt > 0.02f;
      if (isLit) {
        dusk::vgradRect(cv.dl, a0, a1, theme::mix(kWhiteTop, C.hot, 0.34f * litAmt), theme::mix(kWhiteBot, C.hot, 0.50f * litAmt), cv.d(2.0f));
        cv.dl->AddRect(a0, a1, theme::withAlpha(C.hot, 0.85f * litAmt), cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 1.3f);
        dusk::glowDot(cv.dl, ImVec2((a0.x + a1.x) * 0.5f, a1.y - cv.d(9.0f)), cv.d(2.6f), C.hot, C.dark);
      } else {
        const ImU32 wt = (note == hoverNote) ? theme::mix(kWhiteTop, C.hot, 0.14f) : kWhiteTop;
        const ImU32 wb = (note == hoverNote) ? theme::mix(kWhiteBot, C.hot, 0.10f) : kWhiteBot;
        dusk::vgradRect(cv.dl, a0, a1, wt, wb, cv.d(2.0f));
        cv.dl->AddRect(a0, a1, C.wellBorder, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 0.8f);
      }
      if (note % 12 == 0) {
        char oc[16];
        std::snprintf(oc, sizeof oc, "C%d", note / 12 - 1);
        ImGui::PushFont(a.fontMono, cv.font(9.0f));
        cv.dl->AddText(ImVec2(a0.x + cv.d(3.0f), a1.y - cv.d(11.5f)), isLit ? C.hot : C.textFaint, oc);
        ImGui::PopFont();
      }
    }
    for (int i = 0; i + 1 < kWhites; ++i) {
      if (!bAfter[i % 7]) continue;
      const int note = whiteNote(i) + 1;
      const float bx = kp0.x + static_cast<float>(i + 1) * ww - bw * 0.5f;
      const ImVec2 b0(bx, kp0.y + 0.5f), b1(bx + bw, kp0.y + bh);
      const float litAmt = (act && note == playing) ? 1.0f : chLit ? chLit->key(note) : 0.0f;
      const bool isLit = litAmt > 0.02f;
      if (isLit) {
        dusk::vgradRect(cv.dl, b0, b1, theme::mix(kBlackTop, C.hot, 0.55f * litAmt), theme::mix(kBlackBot, C.hot, 0.72f * litAmt), cv.d(2.0f));
        cv.dl->AddRect(b0, b1, C.hot, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 1.2f);
        dusk::glowDot(cv.dl, ImVec2((b0.x + b1.x) * 0.5f, b1.y - cv.d(6.5f)), cv.d(2.1f), C.hot, C.dark);
      } else {
        const ImU32 bt = (note == hoverNote) ? theme::mix(kBlackTop, C.hot, 0.22f) : kBlackTop;
        dusk::vgradRect(cv.dl, b0, b1, bt, kBlackBot, cv.d(2.0f));
        cv.dl->AddRect(b0, b1, C.stageBorder, cv.d(2.0f), ImDrawFlags_RoundCornersBottom, 0.8f);
      }
    }
    if (hov && hoverNote >= 0) {
      a.setHint(ed::noteName(hoverNote) + "   (click or drag to audition · vertical position sets velocity)");
    }
    ImGui::PopID();
  }

  dusk::end(cv);
}

// B2: each editor's top bar on the plugin header row (b2ed strip pass): design x range, centre line, pull.
const pui::HeaderPartsReg kHdrTercet("gl.synth", b2ed::stripParts<editorTrio, 498, 733, 23>);
const pui::HeaderPartsReg kHdrKeys("gl.keys", b2ed::stripParts<editorKeys, 204, 852, 24, 64>);

}  // namespace

bool drawInstrumentEditorJ2(App& a, const PluginTarget& t, float width) {
  const PluginState* st = t.state(a.doc.song());
  if (!st) return false;
  const std::string& ty = st->type;
  if (ty == "gl.synth") {
    editorTrio(a, t, width);
    return true;
  }
  if (ty == "gl.keys") {
    editorKeys(a, t, width);
    return true;
  }
  if (ty == "gl.pads") return drawPadsEditorJ2(a, t, width);
  if (ty == "gl.slicer") return drawSlicerEditorJ2(a, t, width);
  if (ty == "gl.drumrack") return drawDrumRackEditorJ2(a, t, width);
  return false;
}

}  // namespace gl
