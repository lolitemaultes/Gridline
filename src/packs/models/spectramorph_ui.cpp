// Gridline — Spectra Morph editor (gl.spectramorph, approved Option A): the title band; Voice (volume,
// transpose, fine, glide, velocity, voices); the morph square with the four corner programs around it (each
// corner shows its timbre, its zone count and its share of the sound at the current position, from the
// engine's own corner weights; click a corner to show its frames), the motion path the engine runs, the
// motion, rate, X and Y controls; the selected program's spectral frames over time (brighter = louder, the
// sustain loop marked); Amp, Play and the Effects row. The square is a full pad: drag left and right for X,
// up and down for Y, scroll for the motion rate, Shift for fine, double-click to reset, one undo step a
// gesture. Every colour comes from the theme.
// Grid: cards 12 px from the edges and 8 px apart; the Morph | Frames split (x 356 / 364) is shared by the
// Amp | Play row; every knob row of a card on one baseline with equal cells.
#include "app/GsfLive.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../../app/App.h"
#include "../../core/I18n.h"
#include "../spacefx/hb2_row.h"
#include "../spacefx/k401fx_ui.h"
#include "metal_widgets.h"
#include "metal_rt.h"
#include "../../app/GraphDev.h"
#include "../../app/PluginUI.h"

namespace gl::packs::models::metal {

using namespace ui;

namespace {

constexpr float kW = 840, kH = 656;
constexpr float kSplit = 356;  // Morph / Amp right edge; Frames / Play start at kSplit + 8

struct SmUi {
  int prog = 0;  // the corner whose frames show (view state, per person)
};

std::string pct0(double v) {
  char b[16];
  std::snprintf(b, sizeof b, "%.0f%%", v * 100.0);
  return b;
}
std::string secs(double v) {
  char b[16];
  if (v < 1.0) std::snprintf(b, sizeof b, "%.0f ms", v * 1000.0);
  else std::snprintf(b, sizeof b, "%.2f s", v);
  return b;
}
std::string signedUnit(double v, const char* unit) {
  char b[16];
  std::snprintf(b, sizeof b, "%+.0f %s", v, unit);
  return b;
}

// The morph position the engine plays at phase ph (radians) of the motion, from the stored X / Y (spectramorph_dsp.cpp).
ImVec2 motionAt(int mode, float mx, float my, double ph) {
  float x = mx, y = my;
  if (mode == 1) x = 0.5f + 0.5f * static_cast<float>(std::cos(ph)), y = 0.5f + 0.5f * static_cast<float>(std::sin(ph));
  else if (mode == 2) x = 0.5f - 0.5f * static_cast<float>(std::cos(ph));
  else if (mode == 3) y = 0.5f - 0.5f * static_cast<float>(std::cos(ph));
  else if (mode >= 4) x = 0.5f + 0.5f * static_cast<float>(std::sin(ph)), y = 0.5f + 0.5f * static_cast<float>(std::sin(2 * ph));
  return ImVec2(std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f));
}

// The band's right slot: the name of the corner programs this instrument plays (a display, 232 wide at y 9).
void programName(const dusk::Canvas& cv, float x, const std::string& name) {
  const std::string nm = name.empty() ? std::string(i18n::tr("untitled")) : name;
  ImGui::PushFont(app().fontMono, cv.font(10.0f));
  const std::string fit = theme::fitTextMiddle(nm.c_str(), cv.d(216.0f));
  ImGui::PopFont();
  dusk::lg::field(cv, "##progname", x, 9, 232, 24, fit.c_str(), false, cv.c.textDim, "The corner programs this instrument plays", 10.0f);
  if (a11ytree::collecting()) a11ytree::node(a11y::Role::Label, i18n::tr("Programs"), nm);  // K-475 A8c: a display (the programs' name)
}
// B2: the programs' name on the plugin header row.
pui::HeaderParts spectraMorphHeader(App&, const PluginTarget&) {
  pui::HeaderParts p;
  hb2::Row()
      .slot(0, 232, 9, 24,
            [](App& a, const PluginTarget& t, const dusk::Canvas& cv) {
              const PluginState* sp = t.state(a.doc.song());
              if (!sp) return;
              SmData d;
              bool any = false;
              if (parseMorph(sp->data, d))
                for (const auto& pr : d.prog) any = any || !pr.zones.empty();
              if (!any) d = factoryMorph(), d.name = i18n::tr("built-in programs");
              programName(cv, 0, d.name);
            })
      .into(p);
  return p;
}
const pui::HeaderPartsReg kSpectraMorphHeader("gl.spectramorph", spectraMorphHeader);

}  // namespace

void drawSpectraMorph(App& a, const PluginTarget& t, float width) {
  const PluginState* sp = t.state(a.doc.song());
  if (!sp) return;
  const PluginState st = *sp;
  SmUi& u = stateFor<SmUi>(t);
  SmData d;
  bool any = false;
  if (parseMorph(st.data, d))
    for (const auto& pr : d.prog) any = any || !pr.zones.empty();
  if (!any) d = factoryMorph(), d.name = i18n::tr("built-in programs");
  ImGui::PushID("gl.spectramorph");
  // B2: under the plugin header the programs' name is on its row (spectraMorphHeader) and the band is left out.
  const bool hdr = pui::headerDrawn(t);
  hb2::trace(t, "gl.spectramorph", !hdr);
  const dusk::Canvas cv = dusk::begin(width, kW, kH, hdr ? 40.0f : 0.0f);
  dusk::lg::traceCanvas(cv);
  const auto& C = cv.c;
  ImDrawList* dl = cv.dl;
  const ImU32 col = k401fx::familyColour("gl.spectramorph");
  const ImU32 colB = theme::litRole(theme::role::kPaint);
  k401fx::titleBand(a, cv, "gl.spectramorph", kW, hdr ? 0 : 240);
  if (!hdr) programName(cv, kW - 12 - 232, d.name);  // the programs' name at the right of the title band (display)

  // ---- Voice (y 44..136)
  {
    k401fx::section(cv, 12, 44, kW - 24, 92, "VOICE", col);
    const float x0 = 16, w = kW - 32;
    const k401fx::KnobDef ks[5] = {{SmVolume, "Volume", pct0},
                                   {SmTranspose, "Transpose", [](double v) { return signedUnit(v, "st"); }},
                                   {SmFine, "Fine", [](double v) { return signedUnit(v, "ct"); }},
                                   {SmGlide, "Glide", secs},
                                   {SmVelSens, "Velocity", pct0}};
    for (int i = 0; i < 5; ++i) k401fx::knob(a, t, cv, ks[i].param, k401fx::cellX(x0, w, i, 6), 70, ks[i].label, col, 96, ks[i].fmt);
    const float cx = k401fx::cellX(x0, w, 5, 6);
    dusk::lg::valueBar(a, t, cv, SmVoices, cx - 60, 74, 120, 22, "Voices", col, [](double v) { return std::to_string(static_cast<int>(std::lround(v))); });
  }

  // ---- Morph (y 144..444): corners around the square, then motion, rate, X and Y
  const float mx = prmf(st, SmMorphX, 0), my = prmf(st, SmMorphY, 0), rate = prmf(st, SmMorphRate, 0);
  const int mode = prmi(st, SmMorphMode, 0);
  const bool moving = mode > 0 && rate > 0;
  {
    char pos[48];
    std::snprintf(pos, sizeof pos, "X %.0f%%  \xC2\xB7  Y %.0f%%", mx * 100.0, my * 100.0);
    k401fx::section(cv, 12, 144, kSplit - 12, 300, "MORPH", col, pos);
  }
  constexpr float padX = 88, padY = 170, padS = 192, cornerW = 56;
  // corner programs: A bottom left, B bottom right, C top left, D top right (the engine's weights)
  const float cX[4] = {24, padX + padS + 8, 24, padX + padS + 8}, cY[4] = {padY + padS - cornerW, padY + padS - cornerW, padY, padY};
  const float wgt[4] = {(1 - mx) * (1 - my), mx * (1 - my), (1 - mx) * my, mx * my};
  for (int p = 0; p < kSmPrograms; ++p) {
    const ImVec2 q0 = cv.p(cX[p], cY[p]), q1 = cv.p(cX[p] + cornerW, cY[p] + cornerW);
    const auto& zs = d.prog[static_cast<size_t>(p)].zones;
    dl->AddRectFilled(q0, q1, C.wellBg, cv.d(4.0f));
    dl->AddRect(q0, q1, p == u.prog ? C.hot : C.wellBorder, cv.d(4.0f), 0, p == u.prog ? cv.d(1.5f) : 1.0f);
    if (!zs.empty() && !zs[0].frames.empty()) {  // the timbre: the third frame's harmonics
      const auto& fr = zs[0].frames[std::min<size_t>(zs[0].frames.size() - 1, 2)];
      float top = 1e-6f;
      for (float v : fr.amp) top = std::max(top, v);
      const int nb = std::min<int>(16, static_cast<int>(fr.amp.size()));
      const float bx0 = q0.x + cv.d(5.0f), bw = (q1.x - q0.x - cv.d(10.0f)) / static_cast<float>(std::max(1, nb));
      const float base = q1.y - cv.d(5.0f), hmax = (q1.y - q0.y) - cv.d(22.0f);
      for (int k = 0; k < nb; ++k) {
        const float h = std::sqrt(fr.amp[static_cast<size_t>(k)] / top) * hmax;
        dl->AddRectFilled(ImVec2(bx0 + bw * k, base - h), ImVec2(bx0 + bw * (k + 1) - std::max(1.0f, cv.d(1.0f)), base), theme::withAlpha(colB, 0.85f));
      }
    }
    char lbl[24];
    std::snprintf(lbl, sizeof lbl, "%c", 'A' + p);
    k401fx::tag(cv, cX[p] + 5, cY[p] + 4, lbl, p == u.prog ? C.hot : C.textDim, -1, true);
    char share[16];
    std::snprintf(share, sizeof share, "%.0f%%", moving ? 0.0 : wgt[p] * 100.0);
    if (!moving) k401fx::tag(cv, cX[p] + cornerW - 5, cY[p] + 4, share, C.textDim, 1);
    ImGui::SetCursorScreenPos(q0);
    ImGui::PushID(p);
    const bool cornerHit = ImGui::InvisibleButton("##corner", ImVec2(std::max(1.0f, q1.x - q0.x), std::max(1.0f, q1.y - q0.y))); gsf::live::item(("corners/corner[#corner:" + std::to_string(p + 1) + "]").c_str());
    if (a11ytree::collecting()) {  // K-475 A8c: a corner program (A..D), its share of the sound; selected when shown
      a11ytree::node(a11y::Role::Radio, std::string(i18n::tr("Program")) + " " + lbl, share);
      if (p == u.prog) a11ytree::states(a11y::state::Selected);
    }
    if (cornerHit) u.prog = p;
    if (ImGui::IsItemHovered()) {
      char h[160];
      std::snprintf(h, sizeof h, "%s %c: %s, %.0f%% %s   (%s)", i18n::tr("Program"), 'A' + p, i18n::plural(static_cast<long>(zs.size()), "%d zone", "%d zones").c_str(), wgt[p] * 100.0,
                    i18n::tr("of the sound here"), i18n::tr("click to show its frames"));
      a.setHint(h);
    }
    ImGui::PopID();
  }
  // motion, rate, X, Y (y 376: one knob row); drawn before the square so the square is the X control the tests find
  {
    k401fx::comboCell(a, t, cv, SmMorphMode, 80, 380, 112, "Motion");
    k401fx::knob(a, t, cv, SmMorphRate, 188, 380, "Rate", colB, 56,
                 [](double v) {
                   char b[16];
                   std::snprintf(b, sizeof b, v < 10 ? "%.2f Hz" : "%.1f Hz", v);
                   return std::string(b);
                 });
    k401fx::knob(a, t, cv, SmMorphX, 248, 380, "X", colB, 56, pct0);
    k401fx::knob(a, t, cv, SmMorphY, 308, 380, "Y", colB, 56, pct0);
  }
  {
    const ImVec2 p0 = cv.p(padX, padY), p1 = cv.p(padX + padS, padY + padS);
    dl->AddRectFilled(p0, p1, C.wellBg, cv.d(4.0f));
    dl->AddRect(p0, p1, C.wellBorder, cv.d(4.0f), 0, 1.0f);
    for (int i = 1; i < 4; ++i) {
      const float f = static_cast<float>(i) / 4.0f;
      const ImU32 g = i == 2 ? C.gridLine : C.gridSub;
      dl->AddLine(ImVec2(p0.x + (p1.x - p0.x) * f, p0.y), ImVec2(p0.x + (p1.x - p0.x) * f, p1.y), g, 1.0f);
      dl->AddLine(ImVec2(p0.x, p0.y + (p1.y - p0.y) * f), ImVec2(p1.x, p0.y + (p1.y - p0.y) * f), g, 1.0f);
    }
    auto at = [&](ImVec2 n) { return ImVec2(p0.x + n.x * (p1.x - p0.x), p1.y - n.y * (p1.y - p0.y)); };
    if (moving) {  // the path the engine runs over one cycle
      std::vector<ImVec2> path;
      for (int i = 0; i <= 96; ++i) path.push_back(at(motionAt(mode, mx, my, 2.0 * 3.14159265358979 * i / 96.0)));
      dl->AddPolyline(path.data(), static_cast<int>(path.size()), theme::withAlpha(colB, 0.85f), 0, cv.d(1.6f));
      // K-538: the dot where the engine's motion is (its own clock: the samples it rendered), not the UI's clock
      float cyc = 0;
      bool eng = false;
      if (auto rt = a.builder.channelRuntime(t.owner); rt && rt->gen) eng = spectraMorphPhase(rt->gen.get(), cyc);
      const ImVec2 dp = at(motionAt(mode, mx, my, 2.0 * 3.14159265358979 * static_cast<double>(cyc)));
      dusk::glowDot(dl, dp, cv.d(4.5f), C.hot, C.dark);
      // (--dev-input "dot sm.morph": the dot against the engine's position on the path)
      const ImVec2 seg[2] = {ImVec2(dp.x - 1.0f, dp.y), ImVec2(dp.x + 1.0f, dp.y)};
      pui::devDotSet("sm.morph", dp, seg, 2, eng);
      if (eng) pui::devDotWant("sm.morph", at(motionAt(mode, mx, my, 2.0 * 3.14159265358979 * static_cast<double>(cyc))).x);
    } else {
      const ImVec2 c = at(ImVec2(mx, my));
      dl->AddLine(ImVec2(c.x, p0.y), ImVec2(c.x, p1.y), theme::withAlpha(colB, 0.45f), 1.0f);
      dl->AddLine(ImVec2(p0.x, c.y), ImVec2(p1.x, c.y), theme::withAlpha(colB, 0.45f), 1.0f);
      dusk::glowDot(dl, c, cv.d(5.5f), C.hot, C.dark);
    }
    static const char* const kModes[5] = {"static", "circle", "line X", "line Y", "figure eight"};
    dusk::graphPad(a, t, "##morphpad", p0, p1, SmMorphX, SmMorphY, SmMorphRate, true, [&]() {
      const PluginState* now = t.state(a.doc.song());
      const float x = now ? prmf(*now, SmMorphX, 0) : mx, y = now ? prmf(*now, SmMorphY, 0) : my, r = now ? prmf(*now, SmMorphRate, 0) : rate;
      char b[160];
      std::snprintf(b, sizeof b, "X %.0f%%  Y %.0f%%  \xC2\xB7  %s %.2f Hz (%s)  \xC2\xB7  A %.0f%%  B %.0f%%  C %.0f%%  D %.0f%%", x * 100.0, y * 100.0,
                    i18n::tr("rate"), r, i18n::tr(kModes[std::clamp(mode, 0, 4)]), (1 - x) * (1 - y) * 100.0, x * (1 - y) * 100.0, (1 - x) * y * 100.0,
                    x * y * 100.0);
      return std::string(b);
    });
  }

  // ---- Frames of the selected program (y 144..444)
  {
    const float fx = kSplit + 8, fw = kW - 12 - fx;
    const auto [g0, g1] = dusk::well(cv, fx, 144, fw, 300);
    const auto& zs = d.prog[static_cast<size_t>(u.prog)].zones;
    const ImVec2 q0(g0.x + cv.d(10.0f), g0.y + cv.d(28.0f)), q1(g1.x - cv.d(10.0f), g1.y - cv.d(10.0f));
    if (!zs.empty() && !zs[0].frames.empty()) {
      const SmZone& z = zs[0];
      double total = 0;
      for (const auto& f : z.frames) total += std::max(1, f.hold);
      float top = 1e-6f;
      for (const auto& f : z.frames)
        for (float v : f.amp) top = std::max(top, v * f.level);
      const int rows = 48;
      const float W = q1.x - q0.x, H = q1.y - q0.y;
      double t0 = 0;
      for (const auto& f : z.frames) {
        const float x0 = q0.x + static_cast<float>(t0 / total) * W;
        t0 += std::max(1, f.hold);
        const float x1 = q0.x + static_cast<float>(t0 / total) * W;
        for (int k = 0; k < rows && k < static_cast<int>(f.amp.size()); ++k) {
          const float v = std::clamp(f.amp[static_cast<size_t>(k)] * f.level / top, 0.0f, 1.0f);
          if (v < 0.02f) continue;
          const float y1 = q1.y - H * k / rows, y0 = q1.y - H * (k + 1) / rows;
          dl->AddRectFilled(ImVec2(x0, y0), ImVec2(std::max(x0 + 1, x1), y1), theme::withAlpha(C.hot, std::pow(v, 0.6f)));
        }
      }
      if (z.loopStart >= 0 && z.loopEnd > z.loopStart && total > 0) {
        const ImU32 lc = theme::litRole(theme::role::kStamp);
        for (int e : {z.loopStart, z.loopEnd}) {
          const float lx = q0.x + static_cast<float>(e / total) * W;
          dl->AddLine(ImVec2(lx, q0.y), ImVec2(lx, q1.y), lc, cv.d(1.5f));
        }
      }
      char info[128];
      std::snprintf(info, sizeof info, "PROGRAM %c  \xC2\xB7  %zu %s  \xC2\xB7  %zu %s  \xC2\xB7  %.2f s%s", 'A' + u.prog, zs.size(),
                    zs.size() == 1 ? "ZONE" : "ZONES", z.frames.size(), "FRAMES", total * kSmStepSec,
                    z.loopStart >= 0 && z.loopEnd > z.loopStart ? "  \xC2\xB7  LOOP MARKED" : "");
      k401fx::heading(cv, fx + 10, 153, fw - 20, info);
    } else {
      char info[48];
      std::snprintf(info, sizeof info, "PROGRAM %c  \xC2\xB7  EMPTY", 'A' + u.prog);
      k401fx::heading(cv, fx + 10, 153, fw - 20, info);
    }
    ImGui::SetCursorScreenPos(g0);
    ImGui::InvisibleButton("##frames", ImVec2(std::max(1.0f, g1.x - g0.x), std::max(1.0f, g1.y - g0.y)));
    if (ImGui::IsItemHovered())
      a.setHint(i18n::tr("The selected program's spectral frames over time: one row per harmonic (low at the bottom), brighter is louder"));
  }

  // ---- Amp (y 452..544) and Play
  {
    k401fx::section(cv, 12, 452, kSplit - 12, 92, "AMP", col);
    const k401fx::KnobDef ks[4] = {{SmAttack, "Attack", secs}, {SmDecay, "Decay", secs}, {SmSustain, "Sustain", pct0}, {SmRelease, "Release", secs}};
    for (int i = 0; i < 4; ++i) k401fx::knob(a, t, cv, ks[i].param, k401fx::cellX(16, kSplit - 20, i, 4), 478, ks[i].label, col, 80, ks[i].fmt);
  }
  {
    const float x = kSplit + 8, w = kW - 12 - x;
    k401fx::section(cv, x, 452, w, 92, "PLAY", col);
    k401fx::knob(a, t, cv, SmSpeed, k401fx::cellX(x + 4, w - 8, 0, 4), 478, "Speed", col, 100, [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, "x%.2f", v);
      return std::string(b);
    });
    k401fx::comboCell(a, t, cv, SmLoop, k401fx::cellX(x + 4, w - 8, 1, 4), 478, 104, "Loop");
    k401fx::knob(a, t, cv, SmNoise, k401fx::cellX(x + 4, w - 8, 2, 4), 478, "Noise", col, 100, pct0);
    k401fx::knob(a, t, cv, SmNoiseColor, k401fx::cellX(x + 4, w - 8, 3, 4), 478, "Colour", col, 100, pct0);
  }

  // ---- Effects (y 552..644): each effect's switch with its knobs, then Drive, on ten equal cells
  {
    k401fx::section(cv, 12, 552, kW - 24, 92, "EFFECTS", col);
    const float x0 = 16, w = kW - 32;
    auto cx = [&](int i) { return k401fx::cellX(x0, w, i, 10); };
    auto ms = [](double v) {
      char b[16];
      std::snprintf(b, sizeof b, v < 1.0 ? "%.0f ms" : "%.2f s", v < 1.0 ? v * 1000.0 : v);
      return std::string(b);
    };
    k401fx::cellToggle(a, t, cv, SmChorusOn, cx(0), 578, 76, "Chorus", col);
    k401fx::knob(a, t, cv, SmChorusDepth, cx(1), 578, "Depth", col, 76, pct0);
    k401fx::knob(a, t, cv, SmChorusRate, cx(2), 578, "Rate", col, 76, k401fx::hz);
    k401fx::cellToggle(a, t, cv, SmDelayOn, cx(3), 578, 76, "Delay", col);
    k401fx::knob(a, t, cv, SmDelayTime, cx(4), 578, C_("duration", "Time"), col, 76, ms);
    k401fx::knob(a, t, cv, SmDelayFb, cx(5), 578, "Feedback", col, 76, pct0);
    k401fx::cellToggle(a, t, cv, SmReverbOn, cx(6), 578, 76, "Reverb", col);
    k401fx::knob(a, t, cv, SmReverbDecay, cx(7), 578, "Decay", col, 76, pct0);
    k401fx::knob(a, t, cv, SmReverbMix, cx(8), 578, "Mix", col, 76, pct0);
    k401fx::knob(a, t, cv, SmDrive, cx(9), 578, "Drive", col, 76, pct0);
  }
  dusk::end(cv);
  ImGui::PopID();
}

}  // namespace gl::packs::models::metal
