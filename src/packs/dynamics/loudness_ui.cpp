// Gridline — "dynamics" pack: the Loudness editor (gl.emphasis), Dusk Grid layout: a level history with the
// ceiling and the gain taken off, the steady-state curve and the signal chain of the running engine, meters, and
// three cards of the engine's own controls. The engine switch picks which set is shown: each engine reads only its
// own controls (shared: input, link, channels, DC block, level match, delta).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include "../../core/I18n.h"
#include "dyn_dusk_ui.h"
#include "emphasis_ref.h"
#include "hb2_parts.h"
#include "../../core/ClampSafe.h"

namespace gl::packs::dynamics {

using i18n::tr;

namespace {

constexpr float kW = 900.0f, kH = 540.0f;
constexpr const char* kType = "gl.emphasis";

struct Tones {
  ImU32 drive, env, stereo, ceil, out, gr;
};
Tones tones(const dk::Canvas& cv) {
  return {cv.c.hot, theme::litRole(theme::role::kStamp), cv.c.mod, theme::litRole(theme::role::kMute), cv.c.led, theme::litRole(theme::role::kMute)};
}

std::string fmtDb(double v) {
  char b[24];
  std::snprintf(b, sizeof b, "%+.1f dB", v);
  return b;
}
std::string fmtPct(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
  return b;
}
std::string fmtCeilKnob(double v) {
  const double db = emphref::ceilingDb(v);
  char b[24];
  if (db <= -999) std::snprintf(b, sizeof b, "-inf dB");
  else std::snprintf(b, sizeof b, "%.1f dB", db);
  return b;
}
std::string fmtHardness(double v) {
  const int h = std::clamp(static_cast<int>(std::lround(v)), 0, 9);
  char b[24];
  std::snprintf(b, sizeof b, "%d  %.2f ms", h, 1000.0 * static_cast<double>(emphref::window(h)));
  return b;
}

emphref::Settings refSettings(const PluginState& s) {
  emphref::Settings e;
  e.bypass = ui::val(s, EmBypass) >= 0.5f, e.delta = ui::val(s, EmDelta) >= 0.5f, e.truePeak = ui::val(s, EmTruePeak) >= 0.5f;
  e.ms = ui::ival(s, EmStereoMode) == 1, e.levelMatch = ui::val(s, EmLevelMatch) >= 0.5f, e.lowLatency = ui::val(s, EmLowLatency) >= 0.5f;
  e.instant = ui::val(s, EmInstant) >= 0.5f, e.dcBlock = ui::val(s, EmDcBlock) >= 0.5f;
  e.order = std::clamp(ui::ival(s, EmOrder), 0, 3) + 1, e.mode = std::clamp(ui::ival(s, EmMode), 0, 3), e.os = std::clamp(ui::ival(s, EmOs5), 0, 4);
  e.hardness = std::clamp(ui::ival(s, EmHardness), 0, 9);
  e.inDb = std::clamp(static_cast<double>(ui::val(s, EmInput)), 0.0, 24.0), e.link = std::clamp(static_cast<double>(ui::val(s, EmLink)), 0.0, 1.0);
  e.amount = std::clamp(static_cast<double>(ui::val(s, EmAmount)), 0.0, 1.0), e.ceilN = std::clamp(static_cast<double>(ui::val(s, EmCeilKnob)), 0.0, 1.0);
  return e;
}

// The engine's ceiling in dB for the state.
double ceilingOf(const PluginState& st, bool ref) {
  return ref ? std::max(-60.0, emphref::ceilingDb(ui::val(st, EmCeilKnob))) : static_cast<double>(ui::val(st, EmCeiling));
}

// Scrolling history: input (dim fill), output (line in the output colour), gain taken off (a curtain from the top),
// the ceiling dashed. dB axis on the left, newest at the right.
void historyWell(App& a, const PluginTarget& t, const dk::Canvas& cv, const PluginState& st, bool ref, const Tones& K, float x, float y, float w, float h,
                 float in, float out, float gr) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  ui::History& hs = ui::history(t.key() ^ 0x4c4f5544ull);
  if (hs.due(60)) {
    const float v[3] = {in, out, gr};
    hs.push(v, 3);
  }
  const float axisW = cv.d(26.0f), x0 = p0.x + axisW, x1 = p1.x - cv.d(6.0f), top = p0.y + cv.d(24.0f), bot = p1.y - cv.d(8.0f);  // (the legend's line stays free above)
  const float lo = -36.0f, hi = 3.0f;
  auto Y = [&](float db) { return bot - (gl::clampSafe(db, lo, hi) - lo) / (hi - lo) * (bot - top); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (float db = -30.0f; db <= 0.0f; db += 6.0f) {
    cv.dl->AddLine(ImVec2(x0, Y(db)), ImVec2(x1, Y(db)), db == 0.0f ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    char b[8];
    std::snprintf(b, sizeof b, "%.0f", static_cast<double>(db));
    const float tw = ::gl::ui::TextSizeExact(b).x;
    cv.dl->AddText(ImVec2(x0 - cv.d(5.0f) - tw, Y(db) - ImGui::GetFontSize() * 0.5f), cv.c.textDim, b);
  }
  ImGui::PopFont();
  cv.dl->PushClipRect(ImVec2(x0, p0.y + 1.0f), ImVec2(x1, p1.y - 1.0f), true);
  const int cols = std::min(ui::History::N - 1, static_cast<int>((x1 - x0) / std::max(1.0f, cv.d(1.5f))));
  const float dx = (x1 - x0) / static_cast<float>(cols);
  static ImVec2 line[ui::History::N];
  bool any = false;
  for (int i = 0; i < cols; ++i) {
    const float xx = x1 - static_cast<float>(i + 1) * dx;
    const float iv = hs.at(0, i), ov = hs.at(1, i), g = hs.at(2, i);
    if (iv > lo) cv.dl->AddRectFilled(ImVec2(xx, Y(iv)), ImVec2(xx + dx + 0.5f, bot), theme::withAlpha(cv.c.textDim, cv.c.dark ? 0.16f : 0.20f));
    if (g < -0.05f)
      cv.dl->AddRectFilled(ImVec2(xx, top), ImVec2(xx + dx + 0.5f, top + std::min(1.0f, -g / 18.0f) * (bot - top) * 0.45f), theme::withAlpha(K.gr, 0.40f));
    line[i] = ImVec2(xx + dx, Y(ov));
    any = any || ov > lo;
  }
  if (any) dusk::glowPoly(cv.dl, line, cols, K.out, cv.d(1.5f), cv.c.dark);
  const float cy = std::round(Y(static_cast<float>(ceilingOf(st, ref)))) + 0.5f;
  dusk::dashedLine(cv.dl, ImVec2(x0, cy), ImVec2(x1, cy), K.ceil, cv.d(5.0f), cv.d(4.0f), cv.d(1.5f));
  cv.dl->PopClipRect();
  // Legend and the ceiling's value, on the well's top line.
  ImGui::PushFont(nullptr, cv.font(9.6f));
  float lx = x0 + cv.d(6.0f);
  const float ly = p0.y + cv.d(5.0f);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), K.out, false, tr("Output"), cv.c.textDim);
  lx = dusk::legendItem(cv, ImVec2(lx, ly), K.gr, false, tr("Gain taken off"), cv.c.textDim);
  dusk::legendItem(cv, ImVec2(lx, ly), K.ceil, true, tr("Ceiling"), cv.c.textDim);
  ImGui::PopFont();
  (void)a;
}

// Steady-state curve: a held level `in` dBFS comes out at min(in + input gain, ceiling).
void curveWell(const dk::Canvas& cv, const PluginState& st, bool ref, const Tones& K, float x, float y, float w, float h, float inNow) {
  auto [p0, p1] = dusk::well(cv, x, y, w, h);
  const float pad = cv.d(10.0f), x0 = p0.x + cv.d(24.0f), x1 = p1.x - pad, top = p0.y + cv.d(20.0f), bot = p1.y - cv.d(18.0f);
  const float lo = -36.0f, hi = 6.0f;
  auto X = [&](double db) { return x0 + static_cast<float>((std::clamp(db, -36.0, 6.0) - lo) / (hi - lo)) * (x1 - x0); };
  auto Y = [&](double db) { return bot - static_cast<float>((std::clamp(db, -36.0, 6.0) - lo) / (hi - lo)) * (bot - top); };
  ImGui::PushFont(app().fontMono, cv.font(9.0f));
  for (double g : {-24.0, -12.0, 0.0}) {
    cv.dl->AddLine(ImVec2(X(g), top), ImVec2(X(g), bot), g == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    cv.dl->AddLine(ImVec2(x0, Y(g)), ImVec2(x1, Y(g)), g == 0 ? cv.c.gridLine : cv.c.gridSub, 1.0f);
    char b[8];
    std::snprintf(b, sizeof b, "%.0f", g);
    const float tw = ::gl::ui::TextSizeExact(b).x;
    cv.dl->AddText(ImVec2(X(g) - tw * 0.5f, bot + cv.d(3.0f)), cv.c.textDim, b);
    cv.dl->AddText(ImVec2(x0 - cv.d(4.0f) - tw, Y(g) - ImGui::GetFontSize() * 0.5f), cv.c.textDim, b);
  }
  ImGui::PopFont();
  dusk::dashedLine(cv.dl, ImVec2(X(lo), Y(lo)), ImVec2(X(hi), Y(hi)), cv.c.gridLine, cv.d(3.0f), cv.d(3.0f));
  const double gain = ui::val(st, EmInput), ceil = ceilingOf(st, ref);
  ImVec2 pts[64];
  for (int i = 0; i < 64; ++i) {
    const double in = lo + (hi - lo) * i / 63.0;
    pts[i] = ImVec2(X(in), Y(std::min(in + gain, ceil)));
  }
  dusk::glowPoly(cv.dl, pts, 64, K.drive, cv.d(1.8f), cv.c.dark);
  if (inNow > lo) {
    const ImVec2 d(X(inNow), Y(std::min(static_cast<double>(inNow) + gain, ceil)));
    dusk::glowDot(cv.dl, d, cv.d(4.0f), K.ceil, cv.c.dark);
  }
  dk::tag(cv, x + 8, y + 5, tr("IN ACROSS, OUT UP"), cv.c.textDim);
}

// The running engine's stages, each lit when it works on the sound now.
void chainStrip(const dk::Canvas& cv, const PluginState& st, bool ref, const Tones& K, float x, float y, float w) {
  char b[4][32];
  if (ref) {
    const emphref::Settings e = refSettings(st);
    static const int osX[5] = {1, 2, 4, 8, 16};
    std::snprintf(b[0], sizeof b[0], "A  order %d", e.order);
    std::snprintf(b[1], sizeof b[1], "B  %dx  %.2f ms", osX[e.os], 1000.0 * static_cast<double>(emphref::window(e.hardness)));
    std::snprintf(b[2], sizeof b[2], "C  mid / side");
    std::snprintf(b[3], sizeof b[3], e.truePeak ? "D  4 ms  true peak" : "D  4 ms");
    const bool lit[4] = {true, true, e.ms, true};
    const ImU32 col[4] = {K.drive, K.env, K.stereo, K.ceil};
    const float bw = (w - 4.0f) / 2.0f;
    for (int k = 0; k < 4; ++k)
      dk::badge(cv, x + (bw + 4.0f) * static_cast<float>(k % 2), y + 24.0f * static_cast<float>(k / 2), bw, 20, b[k], col[k], lit[k] && !e.bypass);
  } else {
    static const char* chars[4] = {"Balanced", "Loud", "Punchy", "Smooth"};
    std::snprintf(b[0], sizeof b[0], "Emphasis");
    std::snprintf(b[1], sizeof b[1], "%s", chars[std::clamp(ui::ival(st, EmCharacter), 0, 3)]);
    std::snprintf(b[2], sizeof b[2], ui::val(st, EmClipHard) >= 0.5f ? "Hard clip" : "Soft clip");
    std::snprintf(b[3], sizeof b[3], "De-emphasis");
    const bool emph = std::fabs(ui::val(st, EmLowEmph)) > 0.01f || std::fabs(ui::val(st, EmHighEmph)) > 0.01f;
    const bool lit[4] = {emph, true, ui::val(st, EmClip) > 0.001f, emph};
    const ImU32 col[4] = {K.stereo, K.drive, K.ceil, K.stereo};
    const float bw = (w - 4.0f) / 2.0f;
    for (int k = 0; k < 4; ++k)
      dk::badge(cv, x + (bw + 4.0f) * static_cast<float>(k % 2), y + 24.0f * static_cast<float>(k / 2), bw, 20, b[k], col[k], lit[k]);
  }
}

void meterCol(const dk::Canvas& cv, float x, float y, float h, float db, bool reduction, const char* label, ImU32 tone) {
  dusk::meterBar(cv, x, y, 16, h, db, reduction, reduction ? 18.0f : 48.0f);
  char b[16];
  if (reduction) std::snprintf(b, sizeof b, "%.1f", db > -0.05f ? 0.0 : static_cast<double>(db));
  else if (db <= -99.0f) std::snprintf(b, sizeof b, "-inf");
  else std::snprintf(b, sizeof b, "%.1f", static_cast<double>(db));
  const float tw = dk::tagWidth(cv, b), lw = dk::tagWidth(cv, label);
  dk::tag(cv, x + 8 - tw * 0.5f, y + h + 6, b, tone);
  dk::tag(cv, x + 8 - lw * 0.5f, y + h + 20, label, cv.c.textDim);
}

// B2: the band's right slot on the plugin header row: the engine, and (reference) the bypass and the latency.
const char* const kEmEng[2] = {i18n::N_("Legacy"), i18n::N_("Reference")};
std::string latencyText(App& a, const PluginState& st) {
  const double sr = a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0;
  char b[32];
  std::snprintf(b, sizeof b, "%.1f ms", 1000.0 * emphref::latency(refSettings(st), sr) / sr);
  return b;
}
pui::HeaderParts emphasisHeader(App& a, const PluginTarget& t) {
  pui::HeaderParts p;
  const PluginState* sp = t.state(a.doc.song());
  const bool ref = sp && ui::ival(*sp, EmModel) == 1;
  p.switchesW = ref ? hb2::total({hb2::segW(i18n::N_("Engine"), kEmEng, 2), hb2::togW(i18n::N_("Bypass")), hb2::readoutW(i18n::N_("Latency"), latencyText(a, *sp).c_str())})
                    : hb2::total({hb2::segW(i18n::N_("Engine"), kEmEng, 2)});
  p.switches = [](App& a2, const PluginTarget& t2) {
    const PluginState* s2 = t2.state(a2.doc.song());
    if (!s2) return;
    hb2::Row r;
    hb2::seg(a2, t2, r, EmModel, i18n::N_("Engine"), kEmEng, 2);
    if (ui::ival(*s2, EmModel) != 1) return;
    hb2::tog(a2, t2, r, EmBypass, i18n::N_("Bypass"));
    hb2::readout(r, i18n::N_("Latency"), latencyText(a2, *s2).c_str());
  };
  return p;
}
const pui::HeaderPartsReg kEmphasisHeader(kType, emphasisHeader);

}  // namespace

void editorLoudnessFl(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  const bool ref = ui::ival(st, EmModel) == 1;
  ImGui::PushID(kType);
  // B2: under the plugin header the band's right slot is on its row (emphasisHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  const dk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  const Tones K = tones(cv);
  float gr = 0.0f, in = -120.0f;
  if (auto rt = ui::runtime(a, t)) gr = rt->meter.load(), in = rt->input.load();
  const float out = ui::toDb(ui::tapPeak(t.tap(a), 800));

  // ---- title band: name, engine, bypass (reference), latency
  if (!hdr) {
    dk::titleBand(a, cv, kType, 0, 0, kW, 470);
    static const char* eng[2] = {"Legacy", "Reference"};
    dk::tag(cv, 512, 15, tr("ENGINE"), cv.c.textDim, true);
    dk::segTone(a, t, cv, EmModel, 520, 8, 180, 24, eng, 2, cv.c.hot, 9.6f);
    if (ref) {
      dk::toggleTone(a, t, cv, EmBypass, 708, 8, 84, 24, tr("Bypass"), true, K.ceil);
      const int lat = emphref::latency(refSettings(st), a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0);
      char b[32];
      std::snprintf(b, sizeof b, "%.1f ms", 1000.0 * lat / (a.engine.sampleRate() > 0 ? a.engine.sampleRate() : 48000.0));
      dk::tag(cv, kW - 12, 9, tr("LATENCY"), cv.c.textDim, true);
      dk::tag(cv, kW - 12, 21, b, cv.c.text, true);
    }
  }

  // ---- row 1: history, curve and chain, meters
  {
    char cap[48];
    std::snprintf(cap, sizeof cap, "%s %.1f dB", tr("CEILING"), ceilingOf(st, ref));
    dk::cardHead(cv, 12, 44, 520, 262, tr("Level history"), K.out, cap, K.ceil);
    historyWell(a, t, cv, st, ref, K, 22, 72, 500, 224, in, out, gr);
  }
  {
    dk::cardHead(cv, 540, 44, 238, 262, tr("Curve and stages"), K.drive, ref ? tr("RUNNING") : tr("LEGACY"));
    curveWell(cv, st, ref, K, 550, 72, 218, 140, in);
    dk::tag(cv, 550, 218, ref ? tr("SIGNAL STAGES") : tr("LEGACY CHAIN"), cv.c.textDim);
    chainStrip(cv, st, ref, K, 550, 232, 218);
    dk::tag(cv, 550, 284, ref ? tr("C runs in mid / side only") : tr("Emphasis, limiter, de-emphasis"), cv.c.textDim);
  }
  {
    dk::cardHead(cv, 786, 44, 102, 262, tr("Meters"), K.stereo);
    meterCol(cv, 798, 74, 186, gr, true, "GR", K.gr);
    meterCol(cv, 829, 74, 186, out, false, "OUT", K.out);
    meterCol(cv, 860, 74, 186, in, false, "IN", K.stereo);
  }

  // ---- row 2: the engine's controls
  const float y2 = 314, h2 = 214;
  if (ref) {
    dk::cardHead(cv, 12, y2, 280, h2, tr("Input and mode"), K.drive, fmtDb(ui::val(st, EmInput)).c_str());
    dusk::tintKnob(a, t, cv, EmInput, 76, y2 + 36, 52, tr("Input gain"), 110, K.drive, false, fmtDb);
    dk::tag(cv, 138, y2 + 34, tr("LIMITER MODE"), cv.c.textDim);
    static const char* modes[4] = {"Versatile", "Loud", "Transient", "Steady"};
    dk::segTone(a, t, cv, EmMode, 138, y2 + 50, 142, 112, modes, 4, K.drive, 9.6f, 4);
    dk::toggleTone(a, t, cv, EmDcBlock, 22, y2 + h2 - 36, 260, 26, tr("DC block"), true, cv.c.led);

    dk::cardHead(cv, 300, y2, 300, h2, tr("Envelope, hardness and quality"), K.env, fmtHardness(ui::val(st, EmHardness)).c_str());
    dusk::tintKnob(a, t, cv, EmAmount, 342, y2 + 40, 44, tr("Amount"), 80, K.stereo, false, fmtPct);
    dusk::tintKnob(a, t, cv, EmHardness, 424, y2 + 40, 44, tr("Hardness"), 92, K.drive, false, fmtHardness);
    dk::tag(cv, 482, y2 + 34, tr("ENVELOPE ORDER"), cv.c.textDim);
    static const char* ords[4] = {"1", "2", "3", "4"};
    dk::segTone(a, t, cv, EmOrder, 482, y2 + 50, 108, 26, ords, 4, K.env);
    dk::tag(cv, 310, y2 + 124, tr("OVERSAMPLING"), cv.c.textDim);
    static const char* os5[5] = {"Off", "2x", "4x", "8x", "16x"};
    dk::segTone(a, t, cv, EmOs5, 310, y2 + 140, 280, 26, os5, 5, K.stereo);
    dk::toggleTone(a, t, cv, EmInstant, 310, y2 + h2 - 36, 136, 26, tr("Instant recovery"), true, cv.c.led, false, false, 9.6f);
    dk::toggleTone(a, t, cv, EmLowLatency, 454, y2 + h2 - 36, 136, 26, tr("Low latency"), true, cv.c.led, false, false, 9.6f);

    char cc[32];
    std::snprintf(cc, sizeof cc, "%s", fmtCeilKnob(ui::val(st, EmCeilKnob)).c_str());
    dk::cardHead(cv, 608, y2, 280, h2, tr("Stereo and output"), K.ceil, cc);
    dusk::tintKnob(a, t, cv, EmLink, 683, y2 + 40, 44, tr("Stereo link"), 96, K.stereo, false, fmtPct);
    dusk::tintKnob(a, t, cv, EmCeilKnob, 813, y2 + 36, 52, tr("Ceiling"), 104, K.ceil, false, fmtCeilKnob);
    dk::tag(cv, 618, y2 + 124, tr("CHANNELS"), cv.c.textDim);
    static const char* ch[2] = {"L / R", "M / S"};
    dk::segTone(a, t, cv, EmStereoMode, 618, y2 + 140, 120, 26, ch, 2, K.stereo);
    dk::toggleTone(a, t, cv, EmTruePeak, 746, y2 + 140, 132, 26, tr("True peak"), true, K.stereo);
    dk::toggleTone(a, t, cv, EmLevelMatch, 618, y2 + h2 - 36, 126, 26, tr("Level match"), true, cv.c.led);
    dk::toggleTone(a, t, cv, EmDelta, 752, y2 + h2 - 36, 126, 26, tr("Delta"), true, K.ceil);
  } else {
    dk::cardHead(cv, 12, y2, 280, h2, tr("Input and character"), K.drive, fmtDb(ui::val(st, EmInput)).c_str());
    dusk::tintKnob(a, t, cv, EmInput, 76, y2 + 36, 52, tr("Input gain"), 110, K.drive, false, fmtDb);
    dk::tag(cv, 138, y2 + 34, tr("CHARACTER"), cv.c.textDim);
    static const char* chars[4] = {"Balanced", "Loud", "Punchy", "Smooth"};
    dk::segTone(a, t, cv, EmCharacter, 138, y2 + 50, 142, 112, chars, 4, K.drive, 9.6f, 4);
    dk::toggleTone(a, t, cv, EmDcBlock, 22, y2 + h2 - 36, 260, 26, tr("DC block"), true, cv.c.led);

    dk::cardHead(cv, 300, y2, 300, h2, tr("Emphasis and clipper"), K.env);
    dusk::tintKnob(a, t, cv, EmLowEmph, 345, y2 + 42, 40, tr("Low"), 72, K.stereo, false, fmtDb);
    dusk::tintKnob(a, t, cv, EmHighEmph, 415, y2 + 42, 40, tr("High"), 72, K.stereo, false, fmtDb);
    dusk::tintKnob(a, t, cv, EmClip, 485, y2 + 42, 40, tr("Clipper"), 72, K.ceil, false, fmtPct);
    dusk::tintKnob(a, t, cv, EmRelease, 555, y2 + 42, 40, tr("Release"), 72, K.env);
    dk::tag(cv, 310, y2 + 124, tr("OVERSAMPLING"), cv.c.textDim);
    static const char* os3[3] = {"Off", "2x", "4x"};
    dk::segTone(a, t, cv, EmOversample, 310, y2 + 140, 280, 26, os3, 3, K.stereo);
    dk::toggleTone(a, t, cv, EmClipHard, 310, y2 + h2 - 36, 280, 26, tr("Hard clip"), true, K.ceil);

    char cc[32];
    std::snprintf(cc, sizeof cc, "%.1f dB", static_cast<double>(ui::val(st, EmCeiling)));
    dk::cardHead(cv, 608, y2, 280, h2, tr("Stereo and output"), K.ceil, cc);
    dusk::tintKnob(a, t, cv, EmLink, 683, y2 + 40, 44, tr("Stereo link"), 96, K.stereo, false, fmtPct);
    dusk::tintKnob(a, t, cv, EmCeiling, 813, y2 + 36, 52, tr("Ceiling"), 104, K.ceil);
    dk::tag(cv, 618, y2 + 124, tr("CHANNELS"), cv.c.textDim);
    static const char* ch[2] = {"L / R", "M / S"};
    dk::segTone(a, t, cv, EmStereoMode, 618, y2 + 140, 260, 26, ch, 2, K.stereo);
    dk::toggleTone(a, t, cv, EmLevelMatch, 618, y2 + h2 - 36, 126, 26, tr("Level match"), true, cv.c.led);
    dk::toggleTone(a, t, cv, EmDelta, 752, y2 + h2 - 36, 126, 26, tr("Delta"), true, K.ceil);
  }
  hb2::trace(t, kType, cv.p(0, hdr ? 40.0f : 0.0f).y, cv.p(0, kH).y);
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::dynamics
